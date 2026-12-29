// test_kernels.c - every kernel, gate kind and target with random controls and several thread
// counts and chunk sizes, checked on a random state against the simple fp64 reference.
// Two- and three-qubit gates: every set of targets with a random dense matrix.
#define _GNU_SOURCE
#include "bench_utils.h"
#include "circuit.h"
#include "multi_qubit_gate.h"
static double random_unit(void) {
    return 2.0 * rand() / RAND_MAX - 1;
}

// Largest relative error of one multi-qubit gate. Reference: textbook matrix product in fp64.
static double multi_qubit_error(float *state, const float *initial, int n, uint64_t target_mask) {
    const size_t N = (size_t)1 << n;
    const int qubits = __builtin_popcountll(target_mask), dim = 1 << qubits;
    int target[MAX_GATE_QUBITS], found = 0;
    float matrix[2 * MAX_GATE_DIM * MAX_GATE_DIM];
    for (int q = 0; q < n; q++)
        if (target_mask >> q & 1) target[found++] = q;
    for (int x = 0; x < 2 * dim * dim; x++)
        matrix[x] = (float)random_unit();
    memcpy(state, initial, N * 8);
    apply_multi_qubit_gate(state, n, matrix, target_mask);

    double complex *expected = calloc(N, sizeof *expected);
    for (size_t i = 0; i < N; i++) {
        int row = 0;
        for (int j = 0; j < qubits; j++)
            row |= (int)(i >> target[j] & 1) << j;
        for (int column = 0; column < dim; column++) {
            size_t source = i & ~target_mask;
            for (int j = 0; j < qubits; j++)
                source |= (size_t)(column >> j & 1) << target[j];
            const float *u = matrix + 2 * (row * dim + column);
            expected[i] += (u[0] + I * u[1]) * (initial[2 * source] + I * initial[2 * source + 1]);
        }
    }
    double relative;
    max_error(state, expected, n, &relative);
    free(expected);
    return relative;
}

int main(void) {
    int tests = 0, failed = 0;
    double worst = 0;
    srand(7);
    for (int n = 5; n <= 11; n += 3) {
        const size_t N = (size_t)1 << n;
        float *p = alloc_state(n, 0, 0), *p0 = malloc(N * 8);
        double complex *v = malloc(N * 16);
        for (size_t i = 0; i < 2 * N; i++)
            p0[i] = (float)random_unit();
        for (int gate_case = 0; gate_case < 4; gate_case++)
            for (int q = 0; q < n; q++)
                for (int n_controls = 0; n_controls < 4; n_controls++)
                    for (int thread_case = 0; thread_case < 3; thread_case++) {
                        // gate_case: 0 = MAT, 1 = phase, 2 = RZ, 3 = SWAP
                        circuit_gate_t D;
                        memset(&D, 0, sizeof D);
                        gate_t *g = &D.f;
                        if (gate_case == 2 && n_controls) continue;
                        g->kind = gate_case == 0 ? G_MAT : gate_case == 3 ? G_SWAP : G_DIAG;
                        g->t = q;
                        if (gate_case == 3) {
                            do
                                g->t2 = rand() % n;
                            while (g->t2 == q);
                        }
                        for (int k = 0; k < n_controls; k++) {
                            int c = rand() % n;
                            if (c != q && !(gate_case == 3 && c == g->t2)) g->cmask |= 1ull << c;
                        }
                        if (gate_case == 1) {
                            g->t = -1;
                            g->cmask |= 1ull << q;
                        }
                        for (int x = 0; x < 4; x++) {
                            g->m[2 * x] = (float)random_unit();
                            g->m[2 * x + 1] = (float)random_unit();
                            D.d[x] = g->m[2 * x] + I * g->m[2 * x + 1];
                        }
                        for (size_t i = 0; i < N; i++)
                            v[i] = p0[2 * i] + I * p0[2 * i + 1];
                        apply_gate_ref(v, n, &D);
                        for (int kernel = 0; kernel <= HAVE_RVV; kernel++)
                            for (int chunk_bits = 3; chunk_bits <= n; chunk_bits++) {
                                if (gate_case == 0 && q >= chunk_bits) continue;
                                if (gate_case == 3 && (q >= chunk_bits || g->t2 >= chunk_bits))
                                    continue;
                                const int nthreads = (int[]){1, 3, 8}[thread_case];
                                memcpy(p, p0, N * 8);
                                for (size_t c = 0; c < N >> chunk_bits; c++)
                                    for (int t = 0; t < nthreads; t++)
                                        apply_gate(kernel, p, g, c << chunk_bits, chunk_bits, t,
                                                   nthreads);
                                double relative;
                                max_error(p, v, n, &relative);
                                tests++;
                                if (relative > worst) worst = relative;
                                if (!(relative < 1e-6)) {
                                    if (failed++ < 10)
                                        printf("FAILED %s case=%d n=%d q=%d t2=%d c=0x%llx nb=%d "
                                               "T=%d: %.2e\n",
                                               KERNEL_NAMES[kernel], gate_case, n, q, g->t2,
                                               (unsigned long long)g->cmask, chunk_bits, nthreads,
                                               relative);
                                }
                            }
                    }
        for (uint64_t mask = 0; mask < N; mask++) {
            const int qubits = __builtin_popcountll(mask);
            if (qubits != 2 && qubits != 3) continue;
            const double relative = multi_qubit_error(p, p0, n, mask);
            tests++;
            if (relative > worst) worst = relative;
            if (!(relative < 1e-6) && failed++ < 10)
                printf("FAILED multi-qubit n=%d targets=0x%llx: %.2e\n", n,
                       (unsigned long long)mask, relative);
        }
        free(p0);
        free(v);
    }
    printf("kernel test: %d tests, %d failed, largest relative error %.1e (rvv %s)\n", tests,
           failed, worst, HAVE_RVV ? "available" : "NOT available");
    return failed != 0;
}
