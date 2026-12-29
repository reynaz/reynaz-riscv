// prefetch_probe.c - micro-benchmarks that isolate the rules of the hardware prefetcher
// Usage: ./prefetch_probe -t <test> [-r reps] [-s seed] [-e events]
//   -s  seed that shuffles the order of the cases    -e  for example "cycles,instr,0xb8,0xb9"
// Tests (one thread, 4 KiB pages, 256 MiB buffer that starts at a 2 MiB boundary):
//   stride      fixed stride inside a region, regions visited in random order.
//               Question: is the limit the number of accesses per region or the stride itself?
//   runs        one stream: read run_bytes, skip gap_bytes. Run and gap vary independently.
//   streams     two interleaved streams, distance_bytes apart; each reads run_bytes once per
//               16 KiB block. distance_bytes = 0 is the single-stream control.
//               Question: does it matter whether both streams share a 4 KiB or an 8 KiB region?
//   lookahead   train a stream with trained_accesses loads, wait until all prefetches have
//               arrived, then time one load probe_ahead steps further on. A fast load means that
//               the line had been prefetched. trained_accesses = 0 is the control.
//               distance_bytes > 0 interleaves a second stream while training.
//   load_sites  the access pattern of a gate, both streams read by one load instruction or by two.
//               Question: does the prefetcher follow streams by address or by instruction?
//   swpf        the scalar Rx gate with software prefetch, prefetch_lines ahead (0 = none).
//   period      two interleaved streams like in a gate, but the distance between consecutive
//               blocks is free: gap_bytes are skipped after each block. gap_bytes = 0 with
//               run_bytes = distance_bytes is the pattern of a gate.
//               Question: are q7 and q8 slow because the streams jump so often?
//   prefetch_op the scalar Rx gate, 8 lines ahead: prefetch.w, prefetch.r or an ordinary load.
//               Question: why does software prefetch not help at q9?
//   gates       two- and three-qubit gates on the target qubits in `targets`.
//               Question: does the 8 KiB rule predict gates it was not derived from?
// Columns that do not apply to a test are 0. Times are per cache line, and for the tests that run
// the Rx gate (swpf, prefetch_op) per pair.
// With -DTRACE every load is written to stderr instead of being timed (tools/check_patterns.py).
#define _GNU_SOURCE
#include "bench_utils.h"
#include "gate_kernels.h"
#include "multi_qubit_gate.h"
#include "probe_utils.h"

enum { BLOCK = 16384, SLOT = 32768 };
#define BUFFER_BYTES ((size_t)256 << 20)
#define BUFFER_LOG2_AMPLITUDES 25
enum { GATE_LOG2_AMPLITUDES = 22 };

typedef enum { PREFETCH_NONE, PREFETCH_WRITE, PREFETCH_READ, PREFETCH_LOAD } prefetch_op_t;
static const char *PREFETCH_NAMES[] = {"none", "prefetch.w", "prefetch.r", "load"};

typedef struct {
    size_t region, stride, run, gap, distance, offset;
    int trained, ahead, load_sites, prefetch_lines, qubit;
    prefetch_op_t prefetch_op;
    uint64_t target_mask;
} params_t;

static uint32_t *region_order;

#ifdef TRACE
static size_t lines_per_case = 4096;
#else
static size_t lines_per_case = 262144;
#endif

static void shuffle(uint32_t *a, size_t n) {
    for (size_t i = n - 1; i > 0; i--) {
        size_t k = (((size_t)rand() << 15) ^ (size_t)rand()) % (i + 1);
        uint32_t x = a[i];
        a[i] = a[k];
        a[k] = x;
    }
}
static void random_region_order(size_t count) {
    for (size_t i = 0; i < count; i++)
        region_order[i] = (uint32_t)i;
    shuffle(region_order, count);
}

// ---------------- access patterns: each returns the number of cache lines read ----------------
static NO_INLINE size_t run_stride(const params_t *p) {
    const size_t per_region = (p->region + p->stride - 1) / p->stride;
    const size_t regions = min_size(lines_per_case / per_region, BUFFER_BYTES / p->region);
    uint64_t s = 0;
    for (size_t r = 0; r < regions; r++) {
        const char *a = buffer + region_order[r] * p->region;
        for (size_t i = 0; i < per_region; i++)
            s += load(a + i * p->stride);
    }
    sink += s;
    return regions * per_region;
}
static NO_INLINE size_t run_runs(const params_t *p) {
    const size_t count =
        min_size(lines_per_case / (p->run / LINE), BUFFER_BYTES / (p->run + p->gap));
    const char *a = buffer;
    uint64_t s = 0;
    for (size_t r = 0; r < count; r++, a += p->run + p->gap)
        for (size_t i = 0; i < p->run; i += 8)
            s += load(a + i);
    sink += s;
    return count * (p->run / LINE);
}
static NO_INLINE size_t run_streams(const params_t *p) {
    const size_t blocks = min_size(lines_per_case / 16, BUFFER_BYTES / BLOCK);
    uint64_t s = 0;
    for (size_t b = 0; b < blocks; b++) {
        const char *a = buffer + b * BLOCK + p->offset;
        if (p->distance)
            for (size_t i = 0; i < p->run; i += 8) {
                s += load(a + i);
                s += load(a + i + p->distance);
            }
        else
            for (size_t i = 0; i < p->run; i += 8)
                s += load(a + i);
    }
    sink += s;
    return blocks * (p->run / LINE) * (p->distance ? 2 : 1);
}
// Block r starts at offset + r * (distance + run + gap).
static NO_INLINE size_t run_period(const params_t *p) {
    const size_t period = p->distance + p->run + p->gap;
    const size_t blocks = min_size(lines_per_case / (2 * p->run / LINE), BUFFER_BYTES / period);
    uint64_t s = 0;
    for (size_t b = 0; b < blocks; b++) {
        const char *a = buffer + p->offset + b * period;
        for (size_t i = 0; i < p->run; i += 8) {
            s += load(a + i);
            s += load(a + i + p->distance);
        }
    }
    sink += s;
    return blocks * (2 * p->run / LINE);
}
// Both variants read i, i + distance, i + 8, i + 8 + distance, ... like a gate does.
static NO_INLINE size_t run_load_sites(const params_t *p) {
    const size_t d = p->distance, count = lines_per_case / (2 * d / LINE);
    uint64_t s = 0;
    for (size_t r = 0; r < count; r++) {
        const char *a = buffer + p->offset + r * 2 * d;
        if (p->load_sites == 2)
            for (size_t i = 0; i < d; i += 8) {
                s += load(a + i);
                s += load(a + i + d);
            }
        else { // steps alternate between +d and 8 - d, so one load instruction serves both streams
            ptrdiff_t step = (ptrdiff_t)d;
            for (size_t i = 0; i < 2 * d; i += 8) {
                s += load(a);
                a += step;
                step = 8 - step;
            }
        }
    }
    sink += s;
    return count * (2 * d / LINE);
}

// ---------------- lookahead: time of a single load after training ----------------
static void wait_ns(double ns) {
    uint64_t t0 = ticks();
    while ((double)(ticks() - t0) * ns_per_tick < ns) {
    }
}
enum { LOOKAHEAD_SAMPLES = 4000, SETTLE_NS = 2000 };

// Mean time of the probed load in ns, timer overhead included. *slow = share above 100 ns.
// The timer is coarse (24 MHz on the K1), but its phase is random, so the mean is not biased.
static NO_INLINE double run_lookahead(const params_t *p, double *slow) {
#ifdef TRACE
    const int samples = 3;
#else
    const int samples = LOOKAHEAD_SAMPLES;
#endif
    double total = 0;
    int slow_count = 0;
    uint64_t s = 0;
    for (int k = 0; k < samples; k++) {
        const char *a = buffer + (size_t)region_order[k] * SLOT + p->offset;
        // The control trains nothing but probes the same line as the case with 8 accesses.
        const int first_probe = p->trained ? p->trained : 8;
        for (int i = 0; i < p->trained; i++) {
            s += load(a + i * p->stride);
            if (p->distance) s += load(a + i * p->stride + p->distance);
        }
#ifndef TRACE
        wait_ns(SETTLE_NS);
#endif
        const char *target = a + (size_t)(first_probe + p->ahead - 1) * p->stride;
        uint64_t t0 = ticks();
        s += load(p->ahead ? target : a); // ahead = 0: a line that was just read (timer overhead)
        double ns = (double)(ticks() - t0) * ns_per_tick;
        total += ns;
        slow_count += ns > 100;
    }
    sink += s;
    *slow = (double)slow_count / samples;
    return total / samples;
}

// ---------------- swpf: scalar Rx gate with software prefetch ----------------
static inline void prefetch_for_write(const void *p) {
#ifdef __riscv
    // Zicbop prefetch.w, written as its ORI encoding because -march=rv64gcv does not include it
    __asm__ volatile(".insn i 0x13, 6, x0, %0, 3" : : "r"(p) : "memory");
#else
    __builtin_prefetch(p, 1);
#endif
}
static inline void prefetch_for_read(const void *p) {
#ifdef __riscv
    __asm__ volatile(".insn i 0x13, 6, x0, %0, 1" : : "r"(p) : "memory"); // prefetch.r
#else
    __builtin_prefetch(p, 0);
#endif
}
static inline __attribute__((always_inline)) void prefetch_with(prefetch_op_t op, const float *p) {
    if (op == PREFETCH_WRITE) prefetch_for_write(p);
    if (op == PREFETCH_READ) prefetch_for_read(p);
    if (op == PREFETCH_LOAD) (void)load((const char *)p);
}
static NO_INLINE size_t run_prefetch_op(const params_t *p, int n) {
    float *psi = (float *)(buffer + p->offset);
    const float m[8] = {0.8f, 0, 0, -0.6f, 0, -0.6f, 0.8f, 0};
    const uint64_t fixed = 1ull << p->qubit;
    const size_t pairs = (size_t)1 << (n - 1), s = (size_t)1 << p->qubit;
    const size_t ahead = (size_t)p->prefetch_lines * 8;
    for (size_t k = 0; k < pairs; k += 8) {
        size_t i = deposit_bits(k + ahead, fixed);
        prefetch_with(p->prefetch_op, psi + 2 * i);
        prefetch_with(p->prefetch_op, psi + 2 * (i + s));
        mat_scalar(psi, m, deposit_bits(k, fixed), 8, fixed, 0, s);
    }
    return pairs;
}
static size_t run_gates(const params_t *p, int n) {
    static const float rx[8] = {0.8f, 0, 0, -0.6f, 0, -0.6f, 0.8f, 0};
    float matrix[2 * MAX_GATE_DIM * MAX_GATE_DIM];
    tensor_power(matrix, rx, __builtin_popcountll(p->target_mask));
    apply_multi_qubit_gate((float *)(buffer + p->offset), n, matrix, p->target_mask);
    return ((size_t)8 << n) / LINE;
}
static NO_INLINE size_t run_swpf(const params_t *p, int n) {
    float *psi = (float *)(buffer + p->offset);
    const float m[8] = {0.8f, 0, 0, -0.6f, 0, -0.6f, 0.8f, 0};
    const uint64_t fixed = 1ull << p->qubit;
    const size_t pairs = (size_t)1 << (n - 1), s = (size_t)1 << p->qubit;
    const size_t ahead = (size_t)p->prefetch_lines * 8; // 8 amplitudes = one cache line
    for (size_t k = 0; k < pairs; k += 8) {
        if (ahead) {
            size_t i = deposit_bits(k + ahead, fixed);
            prefetch_for_write(psi + 2 * i);
            prefetch_for_write(psi + 2 * (i + s));
        }
        mat_scalar(psi, m, deposit_bits(k, fixed), 8, fixed, 0, s);
    }
    return pairs;
}

// ---------------- test cases ----------------
enum { MAX_CASES = 1024 };
static params_t cases[MAX_CASES];
static int case_count;
static void add_case(params_t p) {
    if (case_count == MAX_CASES) {
        fprintf(stderr, "too many cases\n");
        exit(1);
    }
    cases[case_count++] = p;
}
#define FOR_EACH(type, x, ...)                                                                     \
    for (const type *x = (const type[]){__VA_ARGS__},                                              \
                    *x##_end = x + sizeof((const type[]){__VA_ARGS__}) / sizeof(type);             \
         x < x##_end; x++)

static int build_cases(const char *test) {
    if (!strcmp(test, "stride")) {
        for (size_t region = 4096; region <= 16384; region *= 2)
            for (size_t stride = 64; stride <= region; stride *= 2) {
                add_case((params_t){.region = region, .stride = stride});
                if (stride >= 512 && stride * 3 / 2 <= region)
                    add_case((params_t){.region = region, .stride = stride * 3 / 2});
            }
    } else if (!strcmp(test, "runs")) {
        for (size_t run = 128; run <= 8192; run *= 2)
            for (size_t gap = 128; gap <= 8192; gap *= 2)
                add_case((params_t){.run = run, .gap = gap});
    } else if (!strcmp(test, "streams")) {
        for (size_t run = 1024; run <= 4096; run *= 2)
            for (size_t offset = 0; offset < 8192; offset += 2048) {
                add_case((params_t){.run = run, .offset = offset});
                for (size_t d = run; d <= 8192; d += 1024)
                    add_case((params_t){.run = run, .distance = d, .offset = offset});
            }
    } else if (!strcmp(test, "lookahead")) {
        add_case((params_t){.stride = 64, .trained = 8}); // timer overhead
        for (int trained = 0; trained <= 16; trained = trained ? trained * 2 : 1)
            FOR_EACH(int, ahead, 1, 2, 3, 4, 6, 8, 12, 16, 24, 32) {
                add_case((params_t){.stride = 64, .trained = trained, .ahead = *ahead});
                // the first probed line is the first line of a new 4 KiB or 8 KiB region
                if (trained >= 4)
                    for (size_t edge = 4096; edge <= 8192; edge *= 2)
                        add_case((params_t){.stride = 64,
                                            .trained = trained,
                                            .ahead = *ahead,
                                            .offset = edge - (size_t)trained * 64});
            }
        FOR_EACH(size_t, stride, 256, 512, 1024, 2048)
        FOR_EACH(int, trained, 0, 2, 3, 4, 8)
        FOR_EACH(int, ahead, 1, 2, 4)
        add_case((params_t){.stride = *stride, .trained = *trained, .ahead = *ahead});
        FOR_EACH(size_t, distance, 1024, 2048, 4096, 8192)
        for (size_t offset = 0; offset <= 4096; offset += 4096)
            FOR_EACH(int, ahead, 1, 2, 4, 8)
        add_case((params_t){
            .stride = 64, .trained = 8, .ahead = *ahead, .distance = *distance, .offset = offset});
    } else if (!strcmp(test, "load_sites")) {
        for (size_t d = 256; d <= 16384; d *= 2)
            for (size_t offset = 0; offset <= 4096; offset += 4096)
                for (int sites = 1; sites <= 2; sites++)
                    add_case((params_t){.distance = d, .offset = offset, .load_sites = sites});
    } else if (!strcmp(test, "swpf")) {
        FOR_EACH(int, qubit, 5, 7, 8, 9, 12)
        for (size_t offset = 0; offset <= 4096; offset += 4096)
            FOR_EACH(int, lines, 0, 2, 4, 8, 16, 32, 64)
        add_case((params_t){.qubit = *qubit, .offset = offset, .prefetch_lines = *lines});
    } else if (!strcmp(test, "period")) {
        for (size_t d = 512; d <= 4096; d *= 2)
            for (size_t run = d / 2; run <= d; run *= 2)
                for (size_t period = 2 * d; period <= 32768; period *= 2)
                    for (size_t offset = 0; offset <= 4096; offset += 4096)
                        add_case((params_t){
                            .run = run, .gap = period - d - run, .distance = d, .offset = offset});
    } else if (!strcmp(test, "prefetch_op")) {
        FOR_EACH(int, qubit, 7, 8, 9, 12)
        for (size_t offset = 0; offset <= 4096; offset += 4096)
            for (int op = PREFETCH_NONE; op <= PREFETCH_LOAD; op++)
                add_case((params_t){
                    .qubit = *qubit, .offset = offset, .prefetch_lines = 8, .prefetch_op = op});
    } else if (!strcmp(test, "gates")) {
#define TARGETS2(a, b) (1ull << (a) | 1ull << (b))
#define TARGETS3(a, b, c) (TARGETS2(a, b) | 1ull << (c))
        FOR_EACH(uint64_t, targets, TARGETS2(8, 9), TARGETS2(9, 10), TARGETS2(9, 12),
                 TARGETS2(7, 12), TARGETS2(8, 12), TARGETS2(10, 12), TARGETS2(12, 13),
                 TARGETS3(8, 9, 10), TARGETS3(9, 10, 11), TARGETS3(9, 10, 13), TARGETS3(9, 12, 13),
                 TARGETS3(10, 11, 12), TARGETS3(12, 13, 14))
        for (size_t offset = 0; offset <= 4096; offset += 4096)
            add_case((params_t){.target_mask = *targets, .offset = offset});
    } else
        return 0;
    return 1;
}

static const char *target_names(uint64_t mask) { // "9-12" for qubits 9 and 12, "0" for none
    static char names[64];
    int length = 0;
    strcpy(names, "0");
    for (; mask; mask &= mask - 1)
        length += snprintf(names + length, sizeof names - length, "%s%d", length ? "-" : "",
                           __builtin_ctzll(mask));
    return names;
}

int main(int argc, char **argv) {
    int reps = 3, o;
    unsigned seed = 1;
    const char *test = "", *events = "";
    while ((o = getopt(argc, argv, "t:r:s:e:")) != -1)
        switch (o) {
        case 't':
            test = optarg;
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
        default:
            return 1;
        }
    if (!build_cases(test) || reps < 1 || reps > 100) {
        fprintf(stderr,
                "usage: %s -t stride|runs|streams|lookahead|load_sites|swpf|period|"
                "prefetch_op|gates [-r reps] [-s seed] [-e events]\n",
                argv[0]);
        return 1;
    }
    omp_set_num_threads(1);
    srand(seed);
    // one extra step in log2 size leaves room for offsets and for reading past the last block
    buffer = (char *)alloc_state(BUFFER_LOG2_AMPLITUDES + 1, 0, 0);
    flush_buffer = (char *)alloc_state(20, 0, 0);
    region_order = malloc((BUFFER_BYTES / 4096) * sizeof *region_order);
    const int is_swpf = !strcmp(test, "swpf"), is_lookahead = !strcmp(test, "lookahead"),
              is_prefetch_op = !strcmp(test, "prefetch_op");
    const int n = GATE_LOG2_AMPLITUDES;
    for (size_t i = 0; i < 2 * BUFFER_BYTES / sizeof(float); i++) // touches every page
        ((float *)buffer)[i] = 5e-4f;
    memset(flush_buffer, 1, 8u << 20);
    calibrate_ticks();
    for (int i = case_count - 1; i > 0; i--) {
        int k = rand() % (i + 1);
        params_t x = cases[i];
        cases[i] = cases[k];
        cases[k] = x;
    }
    if (*events && !is_lookahead) pmu_open(events);

    printf("test,region_bytes,stride_bytes,run_bytes,gap_bytes,distance_bytes,offset_bytes,"
           "trained_accesses,probe_ahead,load_sites,prefetch_lines,qubit,prefetch_op,targets,"
           "reps,units,ns_per_unit,ns_per_unit_min,ns_per_unit_max,slow_share");
    for (int k = 0; k < pmu_count; k++)
        printf(",%s_per_unit", pmu_name[k]);
    printf(",multiplexed\n");

    double *t = malloc(reps * sizeof *t), *slow = malloc(reps * sizeof *slow), *c[MAX_EVENTS];
    for (int k = 0; k < MAX_EVENTS; k++)
        c[k] = malloc(reps * sizeof(double));
    load_monitor_start();
    for (int x = 0; x < case_count; x++) {
        const params_t *p = &cases[x];
        size_t units = 0;
        int mux = 0;
#ifdef TRACE
        fprintf(stderr,
                "case %s region=%zu stride=%zu run=%zu gap=%zu distance=%zu offset=%zu "
                "trained=%d ahead=%d load_sites=%d\n",
                test, p->region, p->stride, p->run, p->gap, p->distance, p->offset, p->trained,
                p->ahead, p->load_sites);
#endif
        for (int r = 0; r < reps; r++) {
            if (p->region) random_region_order(BUFFER_BYTES / p->region);
            if (is_lookahead) {
                random_region_order(BUFFER_BYTES / SLOT);
                t[r] = run_lookahead(p, &slow[r]);
                units = LOOKAHEAD_SAMPLES;
                continue;
            }
            slow[r] = 0;
            flush_caches();
            pmu_start();
            double t0 = now_s();
            units = is_swpf                    ? run_swpf(p, n)
                    : !strcmp(test, "stride")  ? run_stride(p)
                    : !strcmp(test, "runs")    ? run_runs(p)
                    : !strcmp(test, "streams") ? run_streams(p)
                    : !strcmp(test, "period")  ? run_period(p)
                    : !strcmp(test, "gates")   ? run_gates(p, n)
                    : is_prefetch_op           ? run_prefetch_op(p, n)
                                               : run_load_sites(p);
            t[r] = (now_s() - t0) * 1e9 / (double)units;
            pmu_stop();
            pmu_collect();
            mux |= pmu_multiplexed;
            for (int k = 0; k < pmu_count; k++)
                c[k][r] = pmu_total[k] < 0 ? -1 : pmu_total[k] / (double)units;
        }
        double median_ns = median(t, reps);
        printf("%s,%zu,%zu,%zu,%zu,%zu,%zu,%d,%d,%d,%d,%d,%s,%s,%d,%zu,%.3f,%.3f,%.3f,%.4f", test,
               p->region, p->stride, p->run, p->gap, p->distance, p->offset, p->trained, p->ahead,
               p->load_sites, p->prefetch_lines, p->qubit, PREFETCH_NAMES[p->prefetch_op],
               target_names(p->target_mask), reps, units, median_ns, t[0], t[reps - 1],
               median(slow, reps));
        for (int k = 0; k < pmu_count; k++)
            printf(",%.5f", median(c[k], reps));
        printf(",%d\n", mux);
        fflush(stdout);
    }
    load_monitor_report();
    return 0;
}
