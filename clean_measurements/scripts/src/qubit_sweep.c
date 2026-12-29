// qubit_sweep.c - one gate (Rx) on every target qubit: time, PMU counters, optional DRAM traffic
// Usage: OMP_NUM_THREADS=T ./qubit_sweep -k scalar|rvv -n 24 [-r reps] [-s seed] [-e events]
//                                        [-D] [-H] [-Q 7,8,9] [-o offset]
//   -s  seed that shuffles the qubit order    -e  for example "cycles,instr,0xb8,0xb9"
//   -D  read DRAM traffic from /dev/ddr_bw    -H  2 MiB pages
//   -Q  only these qubits                     -o  array offset from a 2 MiB boundary, in bytes
//                                                 (multiple of 64)
// For small n one repetition applies the gate inner_reps = max(1, 2^(20-n)) times, so that it
// lasts long enough to be timed.
#define _GNU_SOURCE
#include <math.h>
#include "bench_utils.h"
#include "gate_kernels.h"
#include "ddr_monitor.h"

int main(int argc, char **argv) {
    int n = 24, reps = 5, kernel = -1, measure_ddr = 0, huge = 0, o;
    unsigned seed = 1;
    const char *events = "", *qubit_list = NULL;
    size_t offset = 0;
    while ((o = getopt(argc, argv, "k:n:r:s:e:DHQ:o:")) != -1)
        switch (o) {
        case 'k':
            kernel = parse_kernel(optarg);
            break;
        case 'n':
            n = atoi(optarg);
            break;
        case 'r':
            reps = atoi(optarg);
            break;
        case 's':
            seed = (unsigned)atoi(optarg);
            break;
        case 'e':
            events = optarg;
            break;
        case 'D':
            measure_ddr = 1;
            break;
        case 'H':
            huge = 1;
            break;
        case 'Q':
            qubit_list = optarg;
            break;
        case 'o':
            offset = (size_t)atol(optarg);
            break;
        default:
            return 1;
        }
    const int nthreads = omp_get_max_threads();
    if (kernel < 0) {
        fprintf(stderr,
                "-k must be scalar or rvv (rvv needs a RISC-V build with the vector extension)\n");
        return 1;
    }
    if (n < 4 || n > 30 || reps < 1 || reps > 1000 || nthreads > MAX_THREADS || offset % 64 ||
        offset > (1u << 21)) {
        fprintf(stderr, "invalid argument value\n");
        return 1;
    }

    const size_t N = (size_t)1 << n;
    const int inner_reps = n < 20 ? 1 << (20 - n) : 1;
    float *psi = alloc_state(n, huge, offset);
    const float a0 = (float)(1.0 / sqrt((double)N));
#pragma omp parallel for schedule(static)
    for (size_t i = 0; i < N; i++) {
        psi[2 * i] = a0;
        psi[2 * i + 1] = 0;
    }

    int order[64], nq = 0;
    srand(seed);
    if (qubit_list) {
        char b[128];
        snprintf(b, sizeof b, "%s", qubit_list);
        for (char *p = strtok(b, ","); p; p = strtok(NULL, ",")) {
            int q = atoi(p);
            if (q >= 0 && q < n && nq < 64) order[nq++] = q;
        }
    } else
        for (int q = 0; q < n; q++)
            order[nq++] = q;
    for (int q = nq - 1; q > 0; q--) {
        int k = rand() % (q + 1), x = order[q];
        order[q] = order[k];
        order[k] = x;
    }
    if (*events) pmu_open(events);
    if (measure_ddr && ddrbw_open() < 0) return 2;

    gate_t g = {.kind = G_MAT, .m = {0.8f, 0, 0, -0.6f, 0, -0.6f, 0.8f, 0}, .name = "RX"};
    double *t = malloc(reps * sizeof *t), *s[MAX_EVENTS];
    for (int k = 0; k < MAX_EVENTS; k++)
        s[k] = malloc(reps * sizeof(double));
    printf("kernel,n,threads,qubit,order,reps,inner_reps,ns_per_pair,ns_per_pair_min,ns_per_pair_"
           "max,base_offset_bytes");
    for (int k = 0; k < pmu_count; k++)
        printf(",%s_per_pair", pmu_name[k]);
    printf(",multiplexed");
    if (measure_ddr) printf(",read_gbps,write_gbps,read_ratio,write_ratio,window_s");
    printf("\n");

    load_monitor_start();
    for (int x = 0; x < nq; x++) {
        const int q = g.t = order[x];
        const double pairs = (double)(N / 2) * inner_reps;
        double total_s = 0;
        int mux = 0;
        for (int r = -1; r < reps; r++) { // r = -1: warm-up
            if (r == 0 && measure_ddr) ddrbw_begin();
            double t0 = 0, t1 = 0;
#pragma omp parallel
            {
                const int tid = omp_get_thread_num();
                pmu_start();
#pragma omp barrier
#pragma omp master
                t0 = now_s();
                for (int y = 0; y < inner_reps; y++) {
                    apply_gate(kernel, psi, &g, 0, n, tid, nthreads);
#pragma omp barrier
                }
#pragma omp master
                t1 = now_s();
                pmu_stop();
            }
            if (r < 0) continue;
            t[r] = (t1 - t0) * 1e9 / pairs;
            total_s += t1 - t0;
            pmu_collect();
            mux |= pmu_multiplexed;
            for (int k = 0; k < pmu_count; k++)
                s[k][r] = pmu_total[k] < 0 ? -1 : pmu_total[k] / pairs;
            FAKE_TRAFFIC(8.0 * N * inner_reps, 8.0 * N * inner_reps);
        }
        ddrbw_win w = {0};
        if (measure_ddr) w = ddrbw_end();
        double median_ns = median(t, reps);
        printf("%s,%d,%d,%d,%d,%d,%d,%.4f,%.4f,%.4f,%zu", KERNEL_NAMES[kernel], n, nthreads, q, x,
               reps, inner_reps, median_ns, t[0], t[reps - 1], offset);
        for (int k = 0; k < pmu_count; k++)
            printf(",%.5f", median(s[k], reps));
        printf(",%d", mux);
        if (measure_ddr)
            printf(",%.3f,%.3f,%.3f,%.3f,%.3f", w.cpu_rd / total_s / 1e9, w.cpu_wr / total_s / 1e9,
                   w.cpu_rd / (8.0 * N * inner_reps * reps),
                   w.cpu_wr / (8.0 * N * inner_reps * reps), w.t_s);
        printf("\n");
        fflush(stdout);
    }
    if (measure_ddr) ddrbw_close();
    double norm = 0;
#pragma omp parallel for reduction(+ : norm) schedule(static)
    for (size_t i = 0; i < 2 * N; i++)
        norm += (double)psi[i] * psi[i];
    printf("# norm,%.6f\n", norm);
    load_monitor_report();
    return 0;
}
