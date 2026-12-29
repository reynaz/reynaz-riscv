// probe_utils.h - parts shared by the memory probes: single loads, a timer and a cache flush.
// With -DTRACE every load is written to stderr instead of being timed.
#ifndef PROBE_UTILS_H
#define PROBE_UTILS_H
#include "bench_utils.h"

enum { LINE = 64 };
#define NO_INLINE __attribute__((noinline))

static char *buffer, *flush_buffer;
static volatile uint64_t sink;

// One load instruction. Inline assembly keeps the number of load instructions under control.
static inline __attribute__((always_inline)) uint64_t load(const char *p) {
    uint64_t x;
#ifdef TRACE
    fprintf(stderr, "%zd\n", p - buffer);
    x = 0;
#elif defined(__riscv)
    __asm__ volatile("ld %0, 0(%1)" : "=r"(x) : "r"(p) : "memory");
#else
    __asm__ volatile("mov (%1), %0" : "=r"(x) : "r"(p) : "memory");
#endif
    return x;
}

static inline size_t min_size(size_t a, size_t b) {
    return a < b ? a : b;
}
// ---------------- timer for single loads ----------------
#ifdef __riscv
static inline uint64_t ticks(void) {
    uint64_t t;
    __asm__ volatile("fence iorw, iorw\n\trdtime %0\n\tfence iorw, iorw" : "=r"(t) : : "memory");
    return t;
}
#else
static inline uint64_t ticks(void) {
    return (uint64_t)(now_s() * 1e9);
}
#endif
static double ns_per_tick;
static void calibrate_ticks(void) {
    double t0 = now_s();
    uint64_t c0 = ticks();
    while (now_s() - t0 < 0.05) {
    }
    ns_per_tick = (now_s() - t0) * 1e9 / (double)(ticks() - c0);
}

static void flush_caches(void) { // 8 MiB, the L2 cache has 512 KiB
    uint64_t s = 0;
    for (size_t i = 0; i < (8u << 20); i += LINE)
        s += (uint64_t)flush_buffer[i]++;
    sink += s;
}
#endif
