// gate_pf.c - Tur E (soru 3): blocking q=7-8 yavaslamasini duzeltiyor mu? Prefetcher'in
// ve blocking'in birlikte cozemedigi bir erisim deseni var mi?
//
// gate_sweep ile AYNI Rx cekirdegi (fp32 AoS, pair basina ayni islem), tek thread, sabit cekirdek.
// Iki alt komut:
//
//  q  : tek-qubit kapi, hedef q = 0..12. Her durumda G ardisik kapi ayni hedefe uygulanir.
//       mod  base      : her kapi tam vektor gecisi (gate_sweep gibi)
//            blk       : cache blocking, parca = 2^b amplitude (b=13 -> 64 KB). Parca L2'deyken
//                        G kapinin hepsi uygulanir. ILK kapi parcayi DRAM'den yine q desenine
//                        gore getirir: prefetcher q=7'de basarisizsa bu ilk dokunus yine yavas.
//            blk_touch : blk + parcaya kapidan once sirali bir okuma gecisi (stride 64).
//                        Sirali okuma prefetcher'in en iyi bildigi desen -> parca hizli gelir.
//            swpf      : base + yazilim prefetch (prefetch.w, Zicbop kodlamasi; Tur A'da
//                        kartin bu ipucunu uyguladigi olculdu). D pair ilerideki i ve j satiri.
//            blk_swpf  : blk + ilk kapida yazilim prefetch.
//       G=1: blocking'in hic yardim edemedigi durum (iki global kapi arasinda tek yerel kapi).
//       G=4: blocking'in normalde kazandirdigi durum.
//
//  k  : k-qubit "birlestirilmis" kapi (k tane Rx'in tensor carpimi, gate fusion). Her grup 2^k
//       amplitude, yani 2^k ESZAMANLI akis, uzakliklar 2^t. Hedef kumeleri sabit listede.
//       Prefetcher'in akis tablosu / sayfa ici coklu akis sinirini gercek bir simulator
//       islemiyle test eder. Modlar: base, swpf (G=1); base, blk, blk_touch (G=3).
//
// Derleme (kartta):
//   gcc -O3 -march=rv64gc round_e_prefetcher/src/gate_pf.c -o bin/gate_pf -lm
//   (skaler; gate_sweep v4'teki 37 komut/pair skaler cekirdekle ayni yapi)
// Calistirma:
//   ./bin/gate_pf q 22 [-r 3] [-c 0] [-b 13] [-d 16]
//   ./bin/gate_pf k 22 [-r 3] [-c 0] [-b 13] [-d 16]
//     -d: yazilim prefetch mesafesi, cache satiri cinsinden (varsayilan 16 satir)
// Ortam: PF_RAW, PMU_OFF (pmu.h)
// stdout CSV: cmd,n,targets,mode,G,b,time_ms_per_gate,ns_per_amp,slow_vs_q0,
//             l1d_miss_per_line,<olay>_per (amplitude*kapi basina),mux,checksum
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <math.h>
#include <time.h>
#include <sched.h>
#include <sys/mman.h>
#include "pmu.h"

static float *psi;          // AoS: re,im,re,im...
static size_t N;            // amplitude sayisi
static int REPS = 3, B = 13, PFD = 16;
static pmu_t P;
static char *flushbuf;
#define FLUSH_BYTES (8u << 20)
static volatile double sinkd;

static const float ur[4] = {0.8f, 0.0f, 0.0f, 0.8f};
static const float ui[4] = {0.0f, -0.6f, -0.6f, 0.0f};

static double now(void) {
    struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec + t.tv_nsec * 1e-9;
}
static void flush_caches(void) {
    uint64_t s = 0;
    for (size_t i = 0; i < FLUSH_BYTES; i += 64) { flushbuf[i] += 1; s += flushbuf[i + 8]; }
    sinkd += s;
}
// Zicbop prefetch.w = ORI x0, rs1, 3 ; prefetch.r = ORI x0, rs1, 1 (HINT kodlamasi; zicbop
// desteklemeyen cekirdekte NOP). Tur A zicbop_test: X60 bunlari uyguluyor.
static inline void pf_w(const void *p) {
#ifdef __riscv
    __asm__ volatile(".insn i 0x13, 6, x0, %0, 3" : : "r"(p) : "memory");
#else
    __builtin_prefetch(p, 1);
#endif
}
static inline size_t ins0(size_t k, int q) {
    return ((k >> q) << (q + 1)) | (k & (((size_t)1 << q) - 1));
}

static inline void rx_pair(size_t i, size_t j) {
    float ar = psi[2*i], ai = psi[2*i+1];
    float br = psi[2*j], bi = psi[2*j+1];
    psi[2*i]   = ur[0]*ar - ui[0]*ai + ur[1]*br - ui[1]*bi;
    psi[2*i+1] = ur[0]*ai + ui[0]*ar + ur[1]*bi + ui[1]*br;
    psi[2*j]   = ur[2]*ar - ui[2]*ai + ur[3]*br - ui[3]*bi;
    psi[2*j+1] = ur[2]*ai + ui[2]*ar + ur[3]*bi + ui[3]*br;
}

// [k0,k1) pair araligina q hedefli Rx (pair indeksi), istege bagli yazilim prefetch
static void gate1(int q, size_t k0, size_t k1, int swpf) {
    size_t s = (size_t)1 << q;
    if (!swpf) {
        for (size_t k = k0; k < k1; k++) { size_t i = ins0(k, q); rx_pair(i, i | s); }
        return;
    }
    size_t D = (size_t)PFD * 8;              // 8 amplitude = 1 satir
    for (size_t k = k0; k < k1; k++) {
        if ((k & 7) == 0 && k + D < k1) {     // her 8 pair'de bir (her yeni satirda) ileriyi iste
            size_t i2 = ins0(k + D, q);
            pf_w(&psi[2*i2]); pf_w(&psi[2*(i2 | s)]);
        }
        size_t i = ins0(k, q); rx_pair(i, i | s);
    }
}

static void touch_chunk(size_t a0, size_t a1) {   // amplitude [a0,a1) sirali okuma
    float s = 0;
    for (size_t a = a0; a < a1; a += 8) s += psi[2*a];
    sinkd += s;
}

// ---------- k-qubit birlestirilmis kapi ----------
static int KT[8], KK;                 // hedefler (artan), k
static size_t KOFF[256];              // grup icindeki 2^k ofset
static void kgate_setup(const int *t, int k) {
    KK = k; memcpy(KT, t, k * sizeof *t);
    for (int m = 0; m < (1 << k); m++) {
        size_t o = 0;
        for (int b = 0; b < k; b++) if (m >> b & 1) o |= (size_t)1 << KT[b];
        KOFF[m] = o;
    }
}
static inline size_t kbase(size_t g) { for (int b = 0; b < KK; b++) g = ins0(g, KT[b]); return g; }
static void gatek(size_t g0, size_t g1, int swpf) {
    int M = 1 << KK;
    float re[16], im[16];
    size_t D = (size_t)PFD * 8;
    for (size_t g = g0; g < g1; g++) {
        if (swpf && (g & 7) == 0 && g + D < g1) {
            size_t b2 = kbase(g + D);
            for (int m = 0; m < M; m++) pf_w(&psi[2*(b2 + KOFF[m])]);
        }
        size_t base = kbase(g);
        for (int m = 0; m < M; m++) { re[m] = psi[2*(base+KOFF[m])]; im[m] = psi[2*(base+KOFF[m])+1]; }
        for (int b = 0; b < KK; b++)              // k tane Rx, register'da
            for (int m = 0; m < M; m++) if (!(m >> b & 1)) {
                int j = m | (1 << b);
                float ar = re[m], ai = im[m], br = re[j], bi = im[j];
                re[m] = ur[0]*ar - ui[0]*ai + ur[1]*br - ui[1]*bi;
                im[m] = ur[0]*ai + ui[0]*ar + ur[1]*bi + ui[1]*br;
                re[j] = ur[2]*ar - ui[2]*ai + ur[3]*br - ui[3]*bi;
                im[j] = ur[2]*ai + ui[2]*ar + ur[3]*bi + ui[3]*br;
            }
        for (int m = 0; m < M; m++) { psi[2*(base+KOFF[m])] = re[m]; psi[2*(base+KOFF[m])+1] = im[m]; }
    }
}

enum { M_BASE, M_BLK, M_BLK_TOUCH, M_SWPF, M_BLK_SWPF };
static const char *MN[] = {"base", "blk", "blk_touch", "swpf", "blk_swpf"};

// tek bir uygulama: G kapi, verilen modda. kmode=0: tek qubit q; kmode=1: KT/KK
static void apply(int kmode, int q, int mode, int G) {
    size_t units = kmode ? N >> KK : N / 2;         // pair ya da grup sayisi
    if (mode == M_BASE || mode == M_SWPF) {
        for (int g = 0; g < G; g++) {
            if (kmode) gatek(0, units, mode == M_SWPF); else gate1(q, 0, units, mode == M_SWPF);
        }
        return;
    }
    size_t camp = (size_t)1 << B;                  // parca amplitude sayisi
    size_t cu = kmode ? camp >> KK : camp / 2;      // parca basina birim (hedefler < B oldugu icin parca icinde kapali)
    for (size_t c = 0; c < units; c += cu) {
        if (mode == M_BLK_TOUCH) {
            size_t a0 = (c / cu) * camp;
            touch_chunk(a0, a0 + camp);
        }
        for (int g = 0; g < G; g++) {
            int sw = (mode == M_BLK_SWPF && g == 0);
            if (kmode) gatek(c, c + cu, sw); else gate1(q, c, c + cu, sw);
        }
    }
}

static double q0_ref[8];   // G'ye gore base q=0 suresi (yavaslama icin)

static void measure(const char *cmd, int n, const char *tg, int kmode, int q, int mode, int G, int gi) {
    double t[16], v[16][PMU_MAX]; int mux[16];
    int R = REPS > 16 ? 16 : REPS;
    apply(kmode, q, mode, 1);                       // isinma (sayfa/TLB), olculmez
    for (int r = 0; r < R; r++) {
        flush_caches();
        pmu_start(&P);
        double t0 = now();
        apply(kmode, q, mode, G);
        t[r] = now() - t0;
        pmu_stop(&P);
        memcpy(v[r], P.val, sizeof P.val); mux[r] = P.mux;
    }
    int idx[16]; for (int r = 0; r < R; r++) idx[r] = r;
    for (int a = 0; a < R; a++) for (int b = a + 1; b < R; b++)
        if (t[idx[b]] < t[idx[a]]) { int x = idx[a]; idx[a] = idx[b]; idx[b] = x; }
    int m = idx[R / 2];
    memcpy(P.val, v[m], sizeof P.val); P.mux = mux[m];
    double tg_ms = t[m] * 1e3 / G;
    if (!kmode && q == 0 && mode == M_BASE) q0_ref[gi] = tg_ms;
    double l1 = -1;
    for (int i = 0; i < P.n; i++) if (!strcmp(P.name[i], "l1d_miss")) l1 = P.val[i];
    double amps = (double)N * G, lines = amps / 8;
    double ck = 0; for (size_t a = 0; a < N; a += N / 64) ck += psi[2*a];
    printf("%s,%d,%s,%s,%d,%d,%.3f,%.3f,%.1f,%.4f", cmd, n, tg, MN[mode], G,
           (mode == M_BASE || mode == M_SWPF) ? 0 : B, tg_ms, t[m] * 1e9 / amps,
           q0_ref[gi] > 0 ? 100.0 * (tg_ms / q0_ref[gi] - 1) : 0.0, l1 < 0 ? -1.0 : l1 / lines);
    pmu_row(&P, stdout, amps);
    printf(",%.4g\n", ck);
    fflush(stdout);
}

static void renorm(void) {   // degerler tasmasin diye arada bir normalize et
    for (size_t a = 0; a < N; a++) { psi[2*a] = 1e-3f; psi[2*a+1] = 0; }
}

int main(int argc, char **argv) {
    if (argc < 3) { fprintf(stderr, "kullanim: %s q|k <n> [-r R] [-c core] [-b B] [-d D]\n", argv[0]); return 1; }
    const char *cmd = argv[1];
    int n = atoi(argv[2]), core = 0;
    for (int i = 3; i < argc; i++) {
        if (!strcmp(argv[i], "-r") && i + 1 < argc) REPS = atoi(argv[++i]);
        else if (!strcmp(argv[i], "-c") && i + 1 < argc) core = atoi(argv[++i]);
        else if (!strcmp(argv[i], "-b") && i + 1 < argc) B = atoi(argv[++i]);
        else if (!strcmp(argv[i], "-d") && i + 1 < argc) PFD = atoi(argv[++i]);
    }
    cpu_set_t cs; CPU_ZERO(&cs); CPU_SET(core, &cs);
    if (sched_setaffinity(0, sizeof cs, &cs)) perror("sched_setaffinity");
    N = (size_t)1 << n;
    psi = mmap(0, N * 8, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    flushbuf = mmap(0, FLUSH_BYTES, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (psi == MAP_FAILED || flushbuf == MAP_FAILED) { perror("mmap"); return 1; }
    madvise(psi, N * 8, MADV_NOHUGEPAGE);     // gate_sweep olcumleriyle ayni: 4 KB sayfa
    memset(flushbuf, 1, FLUSH_BYTES);
    renorm();
    pmu_init(&P);
    fprintf(stderr, "gate_pf %s: n=%d (%.0f MB), cekirdek %d, B=%d (%zu KB parca), pf mesafe %d satir, %d sayac\n",
            cmd, n, N * 8.0 / 1048576, core, B, ((size_t)8 << B) >> 10, PFD, P.n);
    printf("cmd,n,targets,mode,G,b,time_ms_per_gate,ns_per_amp,slow_vs_q0_pct,l1d_miss_per_line");
    pmu_header(&P, stdout); printf(",checksum\n");

    if (!strcmp(cmd, "q")) {
        int Gs[2] = {1, 4};
        for (int gi = 0; gi < 2; gi++)
            for (int q = 0; q <= 12 && q < B; q++) {
                char tg[8]; snprintf(tg, sizeof tg, "%d", q);
                for (int mode = 0; mode < 5; mode++) {
                    if (Gs[gi] == 1 && mode == M_BLK) continue;   // G=1'de blk = base (tek gecis)
                    measure("q", n, tg, 0, q, mode, Gs[gi], gi);
                }
                renorm();
            }
    } else if (!strcmp(cmd, "k")) {
        // hedef kumeleri: dusuk/kotu bolge/yuksek/karisik; hepsi < B olmali (blocking icin)
        static const char *sets[] = {"0,1,2", "3,4,5", "5,6,7", "6,7,8", "9,10,11", "1,5,9",
                                     "2,7,12", "0,1,2,3", "5,6,7,8", "3,6,9,12", "8,9,10,11"};
        for (unsigned z = 0; z < sizeof sets / sizeof *sets; z++) {
            int t[8], k = 0; char tmp[32]; snprintf(tmp, sizeof tmp, "%s", sets[z]);
            for (char *p = strtok(tmp, ","); p && k < 4; p = strtok(NULL, ",")) t[k++] = atoi(p);
            if (t[k-1] >= B) continue;
            kgate_setup(t, k);
            char tg[32]; snprintf(tg, sizeof tg, "\"%s\"", sets[z]);
            measure("k", n, tg, 1, 0, M_BASE, 1, 0);
            measure("k", n, tg, 1, 0, M_SWPF, 1, 0);
            measure("k", n, tg, 1, 0, M_BASE, 3, 0);
            measure("k", n, tg, 1, 0, M_BLK, 3, 0);
            measure("k", n, tg, 1, 0, M_BLK_TOUCH, 3, 0);
            renorm();
        }
    } else if (!strcmp(cmd, "check")) {      // dogruluk: her mod base ile ayni sonucu vermeli
        float *ref = malloc(N * 8);
        double worst = 0;
        int sets[3][3] = {{0, 1, 2}, {5, 6, 7}, {1, 4, 7}};
        for (int c = 0; c < 2 + 3; c++) {
            int kmode = c >= 2, q = c == 0 ? 0 : 7 % B;
            if (kmode) kgate_setup(sets[c - 2], 3);
            renorm(); for (size_t a = 0; a < N; a++) psi[2*a+1] = (float)(a % 7) * 1e-4f;
            apply(kmode, q, M_BASE, 3); memcpy(ref, psi, N * 8);
            for (int mode = 1; mode < 5; mode++) {
                renorm(); for (size_t a = 0; a < N; a++) psi[2*a+1] = (float)(a % 7) * 1e-4f;
                apply(kmode, q, mode, 3);
                double d = 0; for (size_t a = 0; a < 2 * N; a++) d = fmax(d, fabs(psi[a] - ref[a]));
                printf("check kmode=%d q=%d mode=%s maxdiff=%g\n", kmode, q, MN[mode], d);
                worst = fmax(worst, d);
            }
        }
        printf("check %s\n", worst < 1e-9 ? "OK" : "HATA");
        free(ref);
    } else { fprintf(stderr, "bilinmeyen komut %s\n", cmd); return 1; }
    return 0;
}
