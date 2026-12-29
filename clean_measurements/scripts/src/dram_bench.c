// dram_bench.c - bytes that really move to and from DRAM (/dev/ddr_bw). Three modes:
//   calib [MiB]              known traffic (read / write / read-write): is the counter right?
//   triad <MiB> <reps>       a = b + s*c: the bandwidth the board can reach (reference point)
//   gate  <n> <reps> <seed>  Rx gate, time and DRAM traffic per target; seed shuffles the order
// The gate loop is the one in round_d_dram_bw/src/gate_sweep_ddr.c.
// Build: gcc -O3 -march=rv64gcv -fopenmp dram_bench.c -o dram_bench   (off the board: -DFAKE_DDR)
#include <stdlib.h>
#include <sys/resource.h>
#include "bench_utils.h"
#include "ddr_monitor.h"

static int run_calibration(size_t mib) {
    size_t n = mib * 1048576 / 8;
    const int passes = 4;
    double expected = (double)passes * n * 8;
    uint64_t *a = aligned_alloc(64, n * 8);
    if (!a) {
        fprintf(stderr, "out of memory\n");
        return 1;
    }
    for (size_t i = 0; i < n; i++)
        a[i] = i;
    if (ddrbw_open() < 0) return 2;
    load_monitor_start();
    printf("test,elapsed_s,expected_mb,cpu_read_mb,cpu_write_mb,ddrc_mb,ddrc_burst_bytes\n");
    for (int m = 0; m < 4; m++) {
        const char *names[] = {"idle", "read", "write", "read_write"};
        uint64_t s = 0;
        ddrbw_begin();
        if (m == 0) usleep(1000000);
        for (int p = 0; m && p < passes; p++) {
            if (m == 1)
                for (size_t i = 0; i < n; i++)
                    s += a[i];
            if (m == 2)
                for (size_t i = 0; i < n; i++)
                    a[i] = i ^ (uint64_t)p;
            if (m == 3)
                for (size_t i = 0; i < n; i++)
                    a[i] += 1;
            __asm__ volatile("" : : "r"(a), "r"(s) : "memory"); // keep the passes from being merged
        }
        FAKE_TRAFFIC(m == 1 || m == 3 ? expected : 0, m >= 2 ? expected : 0);
        ddrbw_win w = ddrbw_end();
        printf("%s,%.3f,%.1f,%.1f,%.1f,%.1f,%d\n", names[m], w.t_s, m ? expected / 1e6 : 0.0,
               w.cpu_rd / 1e6, w.cpu_wr / 1e6, w.ddr_bytes / 1e6, ddrbw_burst);
        fflush(stdout);
    }
    load_monitor_report();
    ddrbw_close();
    free(a);
    return 0;
}

static int run_triad(size_t mib, int reps) {
    size_t n = mib * 1048576 / 8;
    double *a = aligned_alloc(64, n * 8), *expected = aligned_alloc(64, n * 8),
           *c = aligned_alloc(64, n * 8);
    double *tr = malloc(sizeof(double) * reps);
    if (!a || !expected || !c || !tr) {
        fprintf(stderr, "out of memory\n");
        return 1;
    }
#pragma omp parallel for schedule(static)
    for (size_t i = 0; i < n; i++) {
        a[i] = 0;
        expected[i] = 1;
        c[i] = 2;
    }
    if (ddrbw_open() < 0) return 2;
    load_monitor_start();
    double tsum = 0, vec = n * 8.0;
    for (int r = -1; r < reps; r++) {
        if (r == 0) ddrbw_begin();
        double t0 = omp_get_wtime();
#pragma omp parallel for schedule(static)
        for (size_t i = 0; i < n; i++)
            a[i] = expected[i] + 3.0 * c[i];
        double t = omp_get_wtime() - t0;
        __asm__ volatile("" : : "r"(a) : "memory");
        if (r >= 0) {
            tr[r] = t;
            tsum += t;
            FAKE_TRAFFIC(2 * vec, vec);
        }
    }
    ddrbw_win w = ddrbw_end();
    qsort(tr, reps, sizeof(double), compare_doubles);
    printf("threads,array_mib,reps,time_ms_median,stream_gbps,read_gbps,write_gbps,read_ratio,"
           "write_ratio,ddrc_gbps\n");
    printf("%d,%zu,%d,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f\n", omp_get_max_threads(), mib, reps,
           tr[reps / 2] * 1e3, 3 * vec / tr[reps / 2] / 1e9, w.cpu_rd / tsum / 1e9,
           w.cpu_wr / tsum / 1e9, w.cpu_rd / reps / vec, w.cpu_wr / reps / vec,
           w.ddr_bytes / tsum / 1e9);
    load_monitor_report();
    ddrbw_close();
    free(a);
    free(expected);
    free(c);
    free(tr);
    return 0;
}

static int run_gate_sweep(int n, int reps, unsigned seed) {
    size_t N = (size_t)1 << n;
    int nthreads = omp_get_max_threads(), order[64];
    double *tr = malloc(sizeof(double) * reps);
    float *psi = aligned_alloc(64, N * 2 * sizeof(float));
    if (!psi || !tr) {
        fprintf(stderr, "out of memory\n");
        return 1;
    }
#pragma omp parallel for schedule(static)
    for (size_t i = 0; i < N; i++) {
        psi[2 * i] = 1e-3f;
        psi[2 * i + 1] = 0.0f;
    }
    for (int q = 0; q < n; q++)
        order[q] = q;
    srand(seed);
    for (int q = n - 1; q > 0; q--) {
        int k = rand() % (q + 1), x = order[q];
        order[q] = order[k];
        order[k] = x;
    }
    if (ddrbw_open() < 0) return 2;
    load_monitor_start();

    const float ur[4] = {0.8f, 0.0f, 0.0f, 0.8f};
    const float ui[4] = {0.0f, -0.6f, -0.6f, 0.0f};
    const double vec = N * 8.0;
    printf("n,threads,qubit,order,reps,time_ms_median,time_ms_min,ns_per_pair,model_gbps,read_gbps,"
           "write_gbps,"
           "read_ratio,write_ratio,ddrc_gbps,window_s\n");
    for (int k0 = 0; k0 < n; k0++) {
        int q = order[k0];
        size_t s = (size_t)1 << q;
        double tsum = 0;
        for (int r = -1; r < reps; r++) { // r = -1: warm-up
            if (r == 0) ddrbw_begin();
            double t0 = omp_get_wtime();
#pragma omp parallel
            {
#pragma omp for schedule(static) nowait
                for (size_t k = 0; k < N / 2; k++) {
                    size_t i = ((k >> q) << (q + 1)) | (k & (s - 1));
                    size_t j = i | s;
                    float ar = psi[2 * i], ai = psi[2 * i + 1];
                    float br = psi[2 * j], bi = psi[2 * j + 1];
                    psi[2 * i] = ur[0] * ar - ui[0] * ai + ur[1] * br - ui[1] * bi;
                    psi[2 * i + 1] = ur[0] * ai + ui[0] * ar + ur[1] * bi + ui[1] * br;
                    psi[2 * j] = ur[2] * ar - ui[2] * ai + ur[3] * br - ui[3] * bi;
                    psi[2 * j + 1] = ur[2] * ai + ui[2] * ar + ur[3] * bi + ui[3] * br;
                }
            }
            double t = omp_get_wtime() - t0;
            if (r >= 0) {
                tr[r] = t;
                tsum += t;
                FAKE_TRAFFIC(vec, vec);
            }
        }
        ddrbw_win w = ddrbw_end();
        qsort(tr, reps, sizeof(double), compare_doubles);
        double med = tr[reps / 2];
        printf("%d,%d,%d,%d,%d,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f\n", n, nthreads, q,
               k0, reps, med * 1e3, tr[0] * 1e3, med * 1e9 / (N / 2), 2 * vec / med / 1e9,
               w.cpu_rd / tsum / 1e9, w.cpu_wr / tsum / 1e9, w.cpu_rd / reps / vec,
               w.cpu_wr / reps / vec, w.ddr_bytes / tsum / 1e9, w.t_s);
        fflush(stdout);
    }
    // Rx is unitary, so the norm must be preserved (N * 1e-6).
    double norm = 0;
#pragma omp parallel for reduction(+ : norm) schedule(static)
    for (size_t i = 0; i < 2 * N; i++)
        norm += (double)psi[i] * psi[i];
    printf("# norm_ratio,%.6f\n", norm / (N * 1e-6));
    load_monitor_report();
    ddrbw_close();
    free(psi);
    free(tr);
    return 0;
}

int main(int argc, char **argv) {
    if (argc >= 2 && !strcmp(argv[1], "calib"))
        return run_calibration(argc > 2 ? (size_t)atol(argv[2]) : 256);
    if (argc == 4 && !strcmp(argv[1], "triad") && atoi(argv[3]) > 0)
        return run_triad((size_t)atol(argv[2]), atoi(argv[3]));
    if (argc == 5 && !strcmp(argv[1], "gate") && atoi(argv[2]) > 0 && atoi(argv[2]) < 31 &&
        atoi(argv[3]) > 0)
        return run_gate_sweep(atoi(argv[2]), atoi(argv[3]), (unsigned)atoi(argv[4]));
    fprintf(stderr, "usage: %s calib [MiB] | triad <MiB> <reps> | gate <n> <reps> <seed>\n",
            argv[0]);
    return 1;
}
