// gate_kernels.h - gate kernels shared by every benchmark (fp32, AoS: re,im,re,im,...).
//
// The "fixed bits" of a gate are its target bits (held at 0) and its control bits (held at 1).
// Loops visit only the indices that satisfy this condition, so controlled gates waste no steps.
// Next index: i = ((i | fixed) + step) & ~fixed, the same instruction sequence for every qubit.
//
// Two kernels:
//   K_SCALAR : same instructions per pair for every target. Compile with -fno-tree-vectorize.
//   K_RVV    : LMUL=1 vectors (VLEN 256: 8 pairs = one cache line from each stream). For q >= 3
//              the instruction sequence does not depend on q. q=0 uses vlseg4, q=1 uses vlseg8
//              and q=2 uses half vectors. Other gates whose lowest fixed bit is 0 or 1 (for
//              example a CX controlled by q0) fall back to the scalar kernel.
#ifndef GATE_KERNELS_H
#define GATE_KERNELS_H
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#ifdef __riscv_vector
#include <riscv_vector.h>
#define HAVE_RVV 1
#else
#define HAVE_RVV 0
#endif

enum { G_MAT, G_DIAG, G_SWAP };
enum { K_SCALAR, K_RVV };

typedef struct {
    int kind;
    int t;  // MAT: target; DIAG: qubit selecting d0/d1 (-1 = none, d0 only); SWAP: first qubit
    int t2; // SWAP: second qubit
    uint64_t cmask; // apply only where all of these bits are 1
    float m[8];     // MAT: u00 u01 u10 u11 (re,im). DIAG: d0 d1 (re,im)
    char name[8];
} gate_t;

// A DIAG gate with a target (RZ) is uncontrolled and walks the whole vector sequentially, so it
// has no fixed bits.
static inline uint64_t target_bits(const gate_t *g) {
    if (g->kind == G_MAT) return 1ull << g->t;
    if (g->kind == G_SWAP) return (1ull << g->t) | (1ull << g->t2);
    return 0;
}

// First index of work unit u: deposit the bits of u into the positions outside `fixed`.
static inline size_t deposit_bits(size_t u, uint64_t fixed) {
    while (fixed) {
        int p = __builtin_ctzll(fixed);
        u = ((u >> p) << (p + 1)) | (u & (((size_t)1 << p) - 1));
        fixed &= fixed - 1;
    }
    return u;
}

// ---------------- scalar kernels ----------------
static void mat_scalar(float *restrict v, const float *m, size_t i, size_t count, uint64_t fixed,
                       uint64_t c, size_t s) {
    const float ar_ = m[0], ai_ = m[1], br_ = m[2], bi_ = m[3], cr_ = m[4], ci_ = m[5], dr_ = m[6],
                di_ = m[7];
    for (; count; count--) {
        float *x = v + 2 * (i | c), *y = x + 2 * s;
        float ar = x[0], ai = x[1], br = y[0], bi = y[1];
        x[0] = ar_ * ar - ai_ * ai + br_ * br - bi_ * bi;
        x[1] = ar_ * ai + ai_ * ar + br_ * bi + bi_ * br;
        y[0] = cr_ * ar - ci_ * ai + dr_ * br - di_ * bi;
        y[1] = cr_ * ai + ci_ * ar + dr_ * bi + di_ * br;
        i = ((i | fixed) + 1) & ~fixed;
    }
}
static void phase_scalar(float *v, float dr, float di, size_t i, size_t count, uint64_t fixed,
                         uint64_t c) {
    for (; count; count--) {
        float *x = v + 2 * (i | c), ar = x[0], ai = x[1];
        x[0] = dr * ar - di * ai;
        x[1] = dr * ai + di * ar;
        i = ((i | fixed) + 1) & ~fixed;
    }
}
static void swap_scalar(float *v, size_t i, size_t count, uint64_t fixed, uint64_t c, size_t sa,
                        size_t sb) {
    for (; count; count--) {
        float *x = v + 2 * (i | c | sa), *y = v + 2 * (i | c | sb), r = x[0], m = x[1];
        x[0] = y[0];
        x[1] = y[1];
        y[0] = r;
        y[1] = m;
        i = ((i | fixed) + 1) & ~fixed;
    }
}

// ---------------- RVV kernels ----------------
#if HAVE_RVV
typedef vfloat32m1_t vf;
// (or,oi) = p*(ar,ai) + q*(br,bi)
#define CMUL2(or_, oi_, pr, pi, qr, qi, ar, ai, br, bi, vl)                                        \
    vf or_ = __riscv_vfmul_vf_f32m1(ar, pr, vl);                                                   \
    or_ = __riscv_vfnmsac_vf_f32m1(or_, pi, ai, vl);                                               \
    or_ = __riscv_vfmacc_vf_f32m1(or_, qr, br, vl);                                                \
    or_ = __riscv_vfnmsac_vf_f32m1(or_, qi, bi, vl);                                               \
    vf oi_ = __riscv_vfmul_vf_f32m1(ai, pr, vl);                                                   \
    oi_ = __riscv_vfmacc_vf_f32m1(oi_, pi, ar, vl);                                                \
    oi_ = __riscv_vfmacc_vf_f32m1(oi_, qr, bi, vl);                                                \
    oi_ = __riscv_vfmacc_vf_f32m1(oi_, qi, br, vl);
#define G2(x, k) __riscv_vget_v_f32m1x2_f32m1(x, k)
#define G4(x, k) __riscv_vget_v_f32m1x4_f32m1(x, k)
#define G8(x, k) __riscv_vget_v_f32m1x8_f32m1(x, k)

static void mat_rvv_q0(float *v, const float *m, size_t count) { // v: first pair
    while (count) {
        size_t vl = __riscv_vsetvl_e32m1(count);
        vfloat32m1x4_t x = __riscv_vlseg4e32_v_f32m1x4(v, vl);
        vf ar = G4(x, 0), ai = G4(x, 1), br = G4(x, 2), bi = G4(x, 3);
        CMUL2(r0, i0, m[0], m[1], m[2], m[3], ar, ai, br, bi, vl)
        CMUL2(r1, i1, m[4], m[5], m[6], m[7], ar, ai, br, bi, vl)
        __riscv_vsseg4e32_v_f32m1x4(v, __riscv_vcreate_v_f32m1x4(r0, i0, r1, i1), vl);
        v += 4 * vl;
        count -= vl;
    }
}
static void mat_rvv_q1(float *v, const float *m,
                       size_t groups) { // one group = 2 pairs = 4 amplitudes
    while (groups) {
        size_t vl = __riscv_vsetvl_e32m1(groups);
        vfloat32m1x8_t x = __riscv_vlseg8e32_v_f32m1x8(v, vl);
        vf ar = G8(x, 0), ai = G8(x, 1), cr = G8(x, 2), ci = G8(x, 3);
        vf br = G8(x, 4), bi = G8(x, 5), dr = G8(x, 6), di = G8(x, 7);
        CMUL2(r0, i0, m[0], m[1], m[2], m[3], ar, ai, br, bi, vl)
        CMUL2(r1, i1, m[0], m[1], m[2], m[3], cr, ci, dr, di, vl)
        CMUL2(r2, i2, m[4], m[5], m[6], m[7], ar, ai, br, bi, vl)
        CMUL2(r3, i3, m[4], m[5], m[6], m[7], cr, ci, dr, di, vl)
        __riscv_vsseg8e32_v_f32m1x8(v, __riscv_vcreate_v_f32m1x8(r0, i0, r1, i1, r2, i2, r3, i3),
                                    vl);
        v += 8 * vl;
        groups -= vl;
    }
}
// Vector length that does not cross the end of the current run (the contiguous region below the
// lowest fixed bit).
#define RUN_VL(i, run, count)                                                                      \
    ({                                                                                             \
        size_t left_ = (run) - ((i) & ((run) - 1));                                                \
        __riscv_vsetvl_e32m1(left_ < (count) ? left_ : (count));                                   \
    })
static void mat_rvv(float *v, const float *m, size_t i, size_t count, uint64_t fixed, uint64_t c,
                    size_t s) {
    const size_t run = fixed & -fixed;
    while (count) {
        size_t vl = RUN_VL(i, run, count);
        float *x = v + 2 * (i | c), *y = x + 2 * s;
        vfloat32m1x2_t a = __riscv_vlseg2e32_v_f32m1x2(x, vl),
                       b = __riscv_vlseg2e32_v_f32m1x2(y, vl);
        vf ar = G2(a, 0), ai = G2(a, 1), br = G2(b, 0), bi = G2(b, 1);
        CMUL2(r0, i0, m[0], m[1], m[2], m[3], ar, ai, br, bi, vl)
        CMUL2(r1, i1, m[4], m[5], m[6], m[7], ar, ai, br, bi, vl)
        __riscv_vsseg2e32_v_f32m1x2(x, __riscv_vcreate_v_f32m1x2(r0, i0), vl);
        __riscv_vsseg2e32_v_f32m1x2(y, __riscv_vcreate_v_f32m1x2(r1, i1), vl);
        count -= vl;
        i = ((i | fixed) + vl) & ~fixed;
    }
}
static void phase_rvv(float *v, float dr, float di, size_t i, size_t count, uint64_t fixed,
                      uint64_t c) {
    const size_t run = fixed ? (fixed & -fixed) : (size_t)1 << 62;
    while (count) {
        size_t vl = RUN_VL(i, run, count);
        float *x = v + 2 * (i | c);
        vfloat32m1x2_t a = __riscv_vlseg2e32_v_f32m1x2(x, vl);
        vf ar = G2(a, 0), ai = G2(a, 1);
        vf r = __riscv_vfnmsac_vf_f32m1(__riscv_vfmul_vf_f32m1(ar, dr, vl), di, ai, vl);
        vf m = __riscv_vfmacc_vf_f32m1(__riscv_vfmul_vf_f32m1(ai, dr, vl), di, ar, vl);
        __riscv_vsseg2e32_v_f32m1x2(x, __riscv_vcreate_v_f32m1x2(r, m), vl);
        count -= vl;
        i = ((i | fixed) + vl) & ~fixed;
    }
}
static void swap_rvv(float *v, size_t i, size_t count, uint64_t fixed, uint64_t c, size_t sa,
                     size_t sb) {
    const size_t run = fixed & -fixed;
    while (count) {
        size_t vl = RUN_VL(i, run, count); // e32m1 and e64m2 hold the same number of elements
        uint64_t *x = (uint64_t *)(v + 2 * (i | c | sa)), *y = (uint64_t *)(v + 2 * (i | c | sb));
        vuint64m2_t a = __riscv_vle64_v_u64m2(x, vl), b = __riscv_vle64_v_u64m2(y, vl);
        __riscv_vse64_v_u64m2(x, b, vl);
        __riscv_vse64_v_u64m2(y, a, vl);
        count -= vl;
        i = ((i | fixed) + vl) & ~fixed;
    }
}
#endif

// ---------------- interface ----------------
// Apply a gate to the chunk [base, base + 2^chunk_bits) of amplitudes. Units are split between
// nthreads threads, tid being the calling one. The target of MAT and SWAP gates must lie inside
// the chunk. Control bits outside the chunk are tested once against base; if they do not match,
// the chunk is skipped.
static void apply_gate(int kernel, float *psi, const gate_t *g, size_t base, int chunk_bits,
                       int tid, int nthreads) {
    const size_t chunk_mask = ((size_t)1 << chunk_bits) - 1;
    if ((base & g->cmask & ~chunk_mask) != (g->cmask & ~chunk_mask)) return;
    const uint64_t c = g->cmask & chunk_mask, targets = target_bits(g), fixed = c | targets;
    const size_t units = ((size_t)1 << chunk_bits) >> __builtin_popcountll(fixed);
    size_t u0 = units * tid / nthreads, u1 = units * (tid + 1) / nthreads;
    float *v = psi + 2 * base;
    const int use_rvv = HAVE_RVV && kernel == K_RVV && (fixed & 3) == 0;

    if (g->kind == G_DIAG &&
        g->t >= 0) { // RZ: the factor depends on bit t, the access is sequential
        const size_t run = (size_t)1 << g->t;
        const int target_inside = g->t < chunk_bits;
        while (u0 < u1) {
            size_t end = target_inside ? (u0 | (run - 1)) + 1 : u1;
            if (end > u1) end = u1;
            int b = ((base + u0) >> g->t) & 1;
            const float *d = g->m + 2 * b;
#if HAVE_RVV
            if (kernel == K_RVV && end - u0 >= 4)
                phase_rvv(v, d[0], d[1], u0, end - u0, 0, 0);
            else
#endif
                phase_scalar(v, d[0], d[1], u0, end - u0, 0, 0);
            u0 = end;
        }
        return;
    }
    if (u0 >= u1) return;
#if HAVE_RVV
    if (kernel == K_RVV && g->kind == G_MAT && fixed == 1) {
        mat_rvv_q0(v + 4 * u0, g->m, u1 - u0);
        return;
    }
    if (kernel == K_RVV && g->kind == G_MAT && fixed == 2 && !((u0 | u1) & 1)) {
        mat_rvv_q1(v + 4 * u0, g->m, (u1 - u0) / 2);
        return;
    }
#endif
    const size_t i = deposit_bits(u0, fixed), count = u1 - u0;
    switch (g->kind) {
    case G_MAT:
#if HAVE_RVV
        if (use_rvv) {
            mat_rvv(v, g->m, i, count, fixed, c, (size_t)1 << g->t);
            return;
        }
#endif
        mat_scalar(v, g->m, i, count, fixed, c, (size_t)1 << g->t);
        return;
    case G_DIAG:
#if HAVE_RVV
        if (use_rvv) {
            phase_rvv(v, g->m[0], g->m[1], i, count, fixed, c);
            return;
        }
#endif
        phase_scalar(v, g->m[0], g->m[1], i, count, fixed, c);
        return;
    default:
#if HAVE_RVV
        if (use_rvv) {
            swap_rvv(v, i, count, fixed, c, (size_t)1 << g->t, (size_t)1 << g->t2);
            return;
        }
#endif
        swap_scalar(v, i, count, fixed, c, (size_t)1 << g->t, (size_t)1 << g->t2);
        return;
    }
    (void)use_rvv;
}
// Returns -1 if the name is unknown or the kernel is not available in this build.
static inline int parse_kernel(const char *name) {
    if (!strcmp(name, "scalar")) return K_SCALAR;
    if (!strcmp(name, "rvv") && HAVE_RVV) return K_RVV;
    return -1;
}
static const char *const KERNEL_NAMES[] = {"scalar", "rvv"};
#endif
