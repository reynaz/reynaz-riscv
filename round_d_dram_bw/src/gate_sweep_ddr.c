// gate_sweep_ddr.c - gate_sweep v4 ile AYNI Rx kernel'i; her qubit icin DRAM trafigini
// /dev/ddr_bw (SpacemiT ddraxi_mon) ile olcer.
//
// Her q icin: 1 isinma (olculmez) + <tekrar> kez kapi uygulanir. DDR penceresi tekrarlarin
// tamamini kapsar (tek tek kapilar 3-20 ms olabildigi icin, surucu jiffy cozunurlugunde).
//
// Cikti sutunlari (her q icin bir satir):
//   time_ms_med        kapi basina medyan sure
//   model_GBps         gate_sweep'in hesapladigi "etkin" bant: 2*2^n*8 B / sure
//   cpu_rd_GBps        CPU master'inin DRAM'den OKUDUGU bayt / kapi suresi   <- RAM->CPU olculen
//   cpu_wr_GBps        CPU'nun DRAM'e yazdigi bayt / kapi suresi
//   ddrc_GBps          bellek denetleyicisinin gordugu tum okuma+yazma (tum sistem)
//   rd_per_gate_MB     kapi basina DRAM'den okunan MB (beklenen: vektor boyutu = 2^n*8 B)
//   rd_ratio           rd_per_gate / vektor boyutu  (1.0 = her bayt bir kez; >1 = fazladan trafik)
//
// Derleme: gcc -O3 -march=rv64gcv -fopenmp round_d_dram_bw/src/gate_sweep_ddr.c -o bin/gate_sweep_ddr
// Calistirma: OMP_NUM_THREADS=1 ./bin/gate_sweep_ddr <n> <tekrar>
#define _GNU_SOURCE
#include <stdlib.h>
#include <omp.h>
#include "ddrbw.h"

static int cmpd(const void *a, const void *b) {
    double x = *(const double *)a, y = *(const double *)b; return (x > y) - (x < y);
}

int main(int argc, char **argv) {
    int n    = argc > 1 ? atoi(argv[1]) : 24;
    int reps = argc > 2 ? atoi(argv[2]) : 5;
    size_t N = (size_t)1 << n;
    int T = omp_get_max_threads();
    double *tr = malloc(sizeof(double) * (reps > 0 ? reps : 1));

    float *psi = aligned_alloc(64, N * 2 * sizeof(float));
    if (!psi || !tr) { fprintf(stderr, "bellek ayrilamadi\n"); return 1; }
    #pragma omp parallel for schedule(static)
    for (size_t i = 0; i < N; i++) { psi[2*i] = 1e-3f; psi[2*i+1] = 0.0f; }

    if (ddrbw_open() < 0) return 2;
    fprintf(stderr, "n=%d qubit, %.1f MB, %d thread, %d tekrar\n", n, N * 8.0 / 1048576.0, T, reps);

    const float ur[4] = {0.8f, 0.0f, 0.0f, 0.8f};
    const float ui[4] = {0.0f, -0.6f, -0.6f, 0.0f};
    const double vec = N * 8.0;              // state vektoru bayt
    const double model = 2.0 * vec;          // gate_sweep'in varsaydigi trafik (oku + yaz)

    printf("n,threads,qubit,stride_bytes,reps,time_ms_med,time_ms_min,model_GBps,cpu_rd_GBps,cpu_wr_GBps,"
           "cpu_rdwr_GBps,ddrc_GBps,rd_per_gate_MB,wr_per_gate_MB,rd_ratio,wr_ratio,window_s,burst_B\n");

    for (int q = 0; q < n; q++) {
        size_t s = (size_t)1 << q;
        double tsum = 0;
        for (int r = -1; r < reps; r++) {        // r = -1: isinma
            if (r == 0) ddrbw_begin();
            double t0 = omp_get_wtime();
            #pragma omp parallel
            {
                #pragma omp for schedule(static) nowait
                for (size_t k = 0; k < N / 2; k++) {
                    size_t i = ((k >> q) << (q + 1)) | (k & (s - 1)); // q. biti 0
                    size_t j = i | s;                                  // q. biti 1
                    float ar = psi[2*i], ai = psi[2*i+1];
                    float br = psi[2*j], bi = psi[2*j+1];
                    psi[2*i]   = ur[0]*ar - ui[0]*ai + ur[1]*br - ui[1]*bi;
                    psi[2*i+1] = ur[0]*ai + ui[0]*ar + ur[1]*bi + ui[1]*br;
                    psi[2*j]   = ur[2]*ar - ui[2]*ai + ur[3]*br - ui[3]*bi;
                    psi[2*j+1] = ur[2]*ai + ui[2]*ar + ur[3]*bi + ui[3]*br;
                }
            }
            double t = omp_get_wtime() - t0;
            if (r >= 0) { tr[r] = t; tsum += t; }
        }
        ddrbw_win w = ddrbw_end();
        qsort(tr, reps, sizeof(double), cmpd);
        double med = tr[reps / 2];
        printf("%d,%d,%d,%zu,%d,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.2f,%.2f,%.3f,%.3f,%.3f,%d\n",
               n, T, q, s * 8, reps, med * 1e3, tr[0] * 1e3, model / med / 1e9,
               w.cpu_rd / tsum / 1e9, w.cpu_wr / tsum / 1e9, (w.cpu_rd + w.cpu_wr) / tsum / 1e9,
               w.ddr_bytes / tsum / 1e9,
               w.cpu_rd / reps / 1e6, w.cpu_wr / reps / 1e6,
               w.cpu_rd / reps / vec, w.cpu_wr / reps / vec, w.t_s, ddrbw_burst);
        fflush(stdout);
    }
    ddrbw_close();
    free(psi); free(tr);
    return 0;
}
