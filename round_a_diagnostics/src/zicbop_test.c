// zicbop_test.c - Yazilim prefetch (Zicbop: prefetch.r / prefetch.w) X60'ta
// gercekten bir sey yapiyor mu?
//
// Onemli: prefetch.r, RISC-V'de "HINT" olarak kodlanir (rd=x0 olan bir ORI).
// Desteklemeyen islemci onu hata vermeden NOP gibi calistirir. Yani "calisti mi"
// sorusu hata ile degil, SURE ile cevaplanir.
//
// Test: 64 MB'lik bir dizide rastgele siradaki line'lara SIRALI BAGIMLI load'lar
// (her adres bir onceki load'un degerine bagli -> miss'ler ust uste binemez,
// her biri RAM latency'si kadar surer). Adresler onceden bilindigi icin D adim
// ilerideki line'a prefetch verilebilir. Prefetch calisiyorsa load basina sure
// RAM latency'sinden belirgin sekilde duser.
//
// Varyantlar: none (prefetch yok), r_D (prefetch.r, D adim ileri), w_D (prefetch.w)
// Derleme (kartta): gcc -O2 src/zicbop_test.c -o bin/zicbop_test
// Cikti (CSV):      variant,dist,ns_per_load

#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <sched.h>
#include <time.h>

#define LINES (1u << 20)          // 1 M line = 64 MB
#define STEPS (1u << 21)

static inline void pf_r(const void *p) { __asm__ volatile(".insn i 0x13, 6, x0, %0, 1" :: "r"(p) : "memory"); }
static inline void pf_w(const void *p) { __asm__ volatile(".insn i 0x13, 6, x0, %0, 3" :: "r"(p) : "memory"); }
static inline void pf_none(const void *p) { __asm__ volatile("" :: "r"(p)); }

static double now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec * 1e-9; }

static uint32_t *idx; static uint64_t *data; static volatile uint64_t zero_v = 0, sink;

#define LOOP(PF, D)                                                        \
    do {                                                                   \
        uint64_t acc = 0, z = zero_v;                                      \
        double t0 = now();                                                 \
        for (uint32_t k = 0; k < STEPS; k++) {                             \
            PF(&data[(size_t)idx[(k + (D)) & (STEPS - 1)] * 8]);           \
            acc += data[(size_t)(idx[k] + (uint32_t)(acc & z)) * 8];       \
        }                                                                  \
        sink = acc;                                                        \
        res = (now() - t0) * 1e9 / STEPS;                                  \
    } while (0)

int main(void) {
    cpu_set_t s; CPU_ZERO(&s); CPU_SET(0, &s); sched_setaffinity(0, sizeof s, &s);
    data = aligned_alloc(4096, (size_t)LINES * 64);
    idx = malloc(STEPS * sizeof *idx);
    memset(data, 0, (size_t)LINES * 64);
    uint64_t r = 12345;
    for (uint32_t k = 0; k < STEPS; k++) { r ^= r << 13; r ^= r >> 7; r ^= r << 17; idx[k] = r % LINES; }

    printf("variant,dist,ns_per_load\n");
    double res;
    int dists[] = {4, 16, 64};
    for (int rep = 0; rep < 2; rep++) {
        LOOP(pf_none, 16); printf("none,0,%.2f\n", res);
        for (int i = 0; i < 3; i++) {
            int D = dists[i];
            LOOP(pf_r, D); printf("r,%d,%.2f\n", D, res);
            LOOP(pf_w, D); printf("w,%d,%.2f\n", D, res);
        }
        fflush(stdout);
    }
    return 0;
}
