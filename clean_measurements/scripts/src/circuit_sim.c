// circuit_sim.c - circuit simulator built on the kernels in gate_kernels.h
// Usage: OMP_NUM_THREADS=T ./circuit_sim -k scalar|rvv [-B b] [-O] [-r reps] [-c] [-w ref.bin]
//                                        [-q ref.bin] circuit.txt
//   -B b  cache blocking with chunks of 2^b amplitudes (13 = 64 KiB)
//   -O    read each chunk sequentially before its gates run (only with -B)
//   -c    compare the result with an fp64 reference computed on this machine
//   -w    like -c, and also write that reference to a file
//   -q    compare with an fp64 reference file (from Qiskit or from -w)
#define _GNU_SOURCE
#include "bench_utils.h"
#include "circuit.h"

static volatile float touch_sink;
static void pretouch(const float *p, size_t amplitudes) {
    float s = 0;
    for (size_t i = 0; i < 2 * amplitudes; i += 16)
        s += p[i];
    touch_sink = s;
}
static int is_local(const gate_t *g, int b) {
    if (g->kind == G_DIAG) return 1;
    return g->t < b && (g->kind != G_SWAP || g->t2 < b);
}
static void run_circuit(int kernel, float *psi, const circuit_gate_t *gs, int ng, int n,
                        int block_bits, int use_pretouch) {
#pragma omp parallel
    {
        const int nthreads = omp_get_num_threads(), tid = omp_get_thread_num();
        for (int x = 0; x < ng;) {
            int y = x;
            while (block_bits && y < ng && is_local(&gs[y].f, block_bits))
                y++;
            if (y == x) {
                apply_gate(kernel, psi, &gs[x].f, 0, n, tid, nthreads);
                y = x + 1;
            } else {
#pragma omp for schedule(static) nowait
                for (size_t c = 0; c < (size_t)1 << (n - block_bits); c++) {
                    if (use_pretouch)
                        pretouch(psi + ((c << block_bits) * 2), (size_t)1 << block_bits);
                    for (int k = x; k < y; k++)
                        apply_gate(kernel, psi, &gs[k].f, c << block_bits, block_bits, 0, 1);
                }
            }
#pragma omp barrier
            x = y;
        }
    }
}
int main(int argc, char **argv) {
    int kernel = -1, block_bits = 0, use_pretouch = 0, reps = 3, check = 0, o, n, ng;
    const char *ref_in = NULL, *ref_out = NULL;
    while ((o = getopt(argc, argv, "k:B:Or:cq:w:")) != -1)
        switch (o) {
        case 'k':
            kernel = parse_kernel(optarg);
            break;
        case 'B':
            block_bits = atoi(optarg);
            break;
        case 'O':
            use_pretouch = 1;
            break;
        case 'r':
            reps = atoi(optarg);
            break;
        case 'c':
            check = 1;
            break;
        case 'q':
            ref_in = optarg;
            break;
        case 'w':
            ref_out = optarg;
            check = 1;
            break;
        default:
            return 1;
        }
    if (kernel < 0 || optind != argc - 1) {
        fprintf(
            stderr,
            "usage: %s -k scalar|rvv [-B b] [-O] [-r reps] [-c] [-w ref] [-q ref] circuit.txt\n",
            argv[0]);
        return 1;
    }
    circuit_gate_t *gs = read_circuit(argv[optind], &n, &ng);
    if (block_bits >= n) block_bits = 0;
    const size_t N = (size_t)1 << n;
    float *psi = alloc_state(n, 0, 0);
    const char *name = strrchr(argv[optind], '/');
    name = name ? name + 1 : argv[optind];
    int full_passes = 0;
    for (int x = 0; x < ng; x++)
        if (!block_bits || !is_local(&gs[x].f, block_bits)) full_passes++;
    int failed = 0;
    printf("circuit,n,kernel,threads,block_bits,pretouch,gates,full_passes,rep,time_ms\n");
    load_monitor_start();
    for (int r = -1; r < reps; r++) {
#pragma omp parallel for schedule(static)
        for (size_t i = 0; i < 2 * N; i++)
            psi[i] = 0;
        psi[0] = 1;
        double t0 = now_s();
        run_circuit(kernel, psi, gs, ng, n, block_bits, use_pretouch);
        double t = now_s() - t0;
        if (r >= 0) {
            printf("%s,%d,%s,%d,%d,%d,%d,%d,%d,%.3f\n", name, n, KERNEL_NAMES[kernel],
                   omp_get_max_threads(), block_bits, use_pretouch, ng, full_passes, r, t * 1e3);
            fflush(stdout);
        }
    }
    load_monitor_report();
    if (check || ref_in) {
        double complex *v = calloc(N, sizeof *v);
        double b;
        if (!v) {
            perror("reference allocation");
            return 1;
        }
        if (check) {
            v[0] = 1;
            for (int x = 0; x < ng; x++)
                apply_gate_ref(v, n, &gs[x]);
            if (ref_out) {
                FILE *f = fopen(ref_out, "wb");
                if (!f || fwrite(v, sizeof *v, N, f) != N || fclose(f)) {
                    fprintf(stderr, "cannot write %s\n", ref_out);
                    return 1;
                }
            }
            double e = max_error(psi, v, n, &b);
            int ok = b < 1e-4;
            failed |= !ok;
            fprintf(stderr, "%s %s B=%d O=%d T=%d fp64: error %.2e (relative %.2e) %s\n", name,
                    KERNEL_NAMES[kernel], block_bits, use_pretouch, omp_get_max_threads(), e, b,
                    ok ? "OK" : "FAILED");
        }
        if (ref_in) {
            FILE *f = fopen(ref_in, "rb");
            if (!f || fread(v, sizeof *v, N, f) != N) {
                fprintf(stderr, "cannot read %s\n", ref_in);
                return 1;
            }
            fclose(f);
            double e = max_error(psi, v, n, &b);
            int ok = b < 1e-4;
            failed |= !ok;
            fprintf(stderr, "%s %s B=%d O=%d T=%d file: error %.2e (relative %.2e) %s\n", name,
                    KERNEL_NAMES[kernel], block_bits, use_pretouch, omp_get_max_threads(), e, b,
                    ok ? "OK" : "FAILED");
        }
    }
    return failed ? 3 : 0;
}
