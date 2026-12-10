// gs_sim.c - Simulasyon (QEMU cache plugin / gem5) icin gate_sweep surucusu.
// KAPI DONGUSU gate_sweep.c v4 ile BIREBIR AYNI; tek fark: tek bir q icin,
// tek thread, tek uygulama. Simulatorun toplam sayilarindan q'ya ait kismi
// ayirmak icin q < 0 ile sadece baslatma (ilk dokunma) calistirilir ve
// sonuclardan cikarilir.
//
// Derleme (cross): riscv64-linux-gnu-gcc-14 -O3 -march=rv64gcv -static sim/gs_sim.c -o gs_sim
// Calistirma:      ./gs_sim <n> <q>      (q = -1: sadece baslatma)
//                  ./gs_sim <n> <q> 2    (isinma + olculen = 2 uygulama)

#include <stdio.h>
#include <stdlib.h>

int main(int argc, char **argv) {
    int n = argc > 1 ? atoi(argv[1]) : 20;
    int q = argc > 2 ? atoi(argv[2]) : 0;
    int apps = argc > 3 ? atoi(argv[3]) : 1;
    size_t N = (size_t)1 << n;
    float *psi = aligned_alloc(64, N * 2 * sizeof(float));
    if (!psi) return 1;
    for (size_t i = 0; i < N; i++) { psi[2*i] = 1e-3f; psi[2*i+1] = 0.0f; }

    const float ur[4] = {0.8f, 0.0f, 0.0f, 0.8f};
    const float ui[4] = {0.0f, -0.6f, -0.6f, 0.0f};
    if (q >= 0) {
        size_t s = (size_t)1 << q;
        for (int a = 0; a < apps; a++) {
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
    }
    double sum = 0;                    // derleyici dongu sonucunu atmasin
    for (size_t i = 0; i < N; i += 4096) sum += psi[2*i];
    printf("n=%d q=%d apps=%d check=%g\n", n, q, apps, sum);
    free(psi);
    return 0;
}
