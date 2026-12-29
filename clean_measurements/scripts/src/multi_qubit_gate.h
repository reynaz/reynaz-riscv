// multi_qubit_gate.h - scalar k-qubit gate with a dense 2^k x 2^k matrix (fp32, AoS).
//
// Every step reads 2^k amplitudes, one from each stream, and writes them back. As in
// gate_kernels.h, the instruction sequence does not depend on the target qubits.
#ifndef MULTI_QUBIT_GATE_H
#define MULTI_QUBIT_GATE_H
#include "gate_kernels.h"

enum { MAX_GATE_QUBITS = 3, MAX_GATE_DIM = 1 << MAX_GATE_QUBITS };

// Bit j of a matrix index belongs to the j-th lowest bit of target_mask.
// matrix: row-major complex numbers (re,im). `groups` steps are done from the first group on.
static inline __attribute__((always_inline)) void multi_qubit_kernel(float *restrict state,
                                                                     const float *restrict matrix,
                                                                     uint64_t target_mask,
                                                                     int qubits, size_t groups) {
    const int dim = 1 << qubits;
    size_t stream[MAX_GATE_DIM] = {0};
    uint64_t remaining = target_mask;
    for (int j = 0; j < qubits; j++, remaining &= remaining - 1)
        for (int x = 0; x < dim; x++)
            if (x >> j & 1) stream[x] += (size_t)(remaining & -remaining);

    for (size_t base = 0; groups; groups--) {
        float re[MAX_GATE_DIM], im[MAX_GATE_DIM];
        for (int x = 0; x < dim; x++) {
            re[x] = state[2 * (base + stream[x])];
            im[x] = state[2 * (base + stream[x]) + 1];
        }
        for (int row = 0; row < dim; row++) {
            const float *u = matrix + 2 * row * dim;
            float sum_re = 0, sum_im = 0;
            for (int x = 0; x < dim; x++) {
                sum_re += u[2 * x] * re[x] - u[2 * x + 1] * im[x];
                sum_im += u[2 * x] * im[x] + u[2 * x + 1] * re[x];
            }
            state[2 * (base + stream[row])] = sum_re;
            state[2 * (base + stream[row]) + 1] = sum_im;
        }
        base = ((base | target_mask) + 1) & ~target_mask;
    }
}

// Constant qubit counts let the compiler unroll the matrix loops.
static __attribute__((noinline)) void apply_two_qubit_gate(float *state, const float *matrix,
                                                           uint64_t target_mask, size_t groups) {
    multi_qubit_kernel(state, matrix, target_mask, 2, groups);
}
static __attribute__((noinline)) void apply_three_qubit_gate(float *state, const float *matrix,
                                                             uint64_t target_mask, size_t groups) {
    multi_qubit_kernel(state, matrix, target_mask, 3, groups);
}
static void apply_multi_qubit_gate(float *state, int n, const float *matrix, uint64_t target_mask) {
    const int qubits = __builtin_popcountll(target_mask);
    const size_t groups = (size_t)1 << (n - qubits);
    if (qubits == 2)
        apply_two_qubit_gate(state, matrix, target_mask, groups);
    else
        apply_three_qubit_gate(state, matrix, target_mask, groups);
}

// Tensor product of the same single-qubit matrix on every target qubit.
static void tensor_power(float *matrix, const float *single, int qubits) {
    const int dim = 1 << qubits;
    for (int row = 0; row < dim; row++)
        for (int column = 0; column < dim; column++) {
            float re = 1, im = 0;
            for (int j = 0; j < qubits; j++) {
                const float *u = single + 4 * (row >> j & 1) + 2 * (column >> j & 1);
                const float next_re = re * u[0] - im * u[1];
                im = re * u[1] + im * u[0];
                re = next_re;
            }
            matrix[2 * (row * dim + column)] = re;
            matrix[2 * (row * dim + column) + 1] = im;
        }
}
#endif
