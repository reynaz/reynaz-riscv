// block_probe.c - why are q7 and q8 slow although the prefetcher works?
// Usage: ./block_probe -t <test> [-r reps] [-s seed] [-e events]
//   -s  seed that shuffles the order of the cases    -e  for example "cycles,instr,0xb8,0xb9"
//
// A gate on qubit q reads blocks of two streams: A = [0, d) and B = [d, 2d) with d = 8 * 2^q bytes,
// interleaved, and the next block follows directly (period 2d). Hypothesis: the prefetcher tracks
// 8 KiB regions, and a new block inside the same region disturbs it.
// Tests (one thread, loads only except for `gate`, 4 KiB pages, buffer aligned to 2 MiB):
//   order     the blocks of a gate, all of them, but consecutive blocks are hop_bytes apart. The
//             reordering stays inside windows of window_bytes. hop = period is the gate itself.
//             Question: is it the region, or do sparse blocks help for another reason?
//   period    blocks period_bytes apart, also between powers of two.
//             Question: is the limit really 8 KiB?
//   streams   the same blocks, but only stream A, only B or both are read.
//   offset    the gate pattern with different start addresses.
//   position  time of the first load of one cache line, by its position in the block.
//             Question: are the lines right after a jump the slow ones?
//   gate      the real Rx gate (scalar and RVV) with the block orders of the `order` test. hop = 0
//             is the ordinary gate loop. The reordered gate is first checked to give exactly the
//             same state. Question: is the block order a usable optimisation?
// Times are per cache line; for `position` per timed load, timer overhead included.
// With -DTRACE every load is written to stderr (tools/check_block_patterns.py).
#define _GNU_SOURCE
#include "gate_kernels.h"
#include "probe_utils.h"

#define KIB 1024u
#define BUFFER_BYTES ((size_t)256 << 20)
#define BUFFER_LOG2_AMPLITUDES 25

enum { STREAM_A = 1, STREAM_B = 2, BOTH_STREAMS = 3 };
enum { GATE_LOG2_AMPLITUDES = 22 };
static const char *STREAM_NAMES[] = {"-", "A", "B", "AB"};

typedef struct {
    size_t distance, period; // stream B starts `distance` bytes after A, which is also the run
    size_t hop, window;      // block order, 0 = ascending
    size_t offset;
    int streams;
    int timed_stream, timed_line; // position test only
    int kernel;                   // gate test only
} params_t;

#ifdef TRACE
static size_t lines_per_case = 65536;
#else
static size_t lines_per_case = 262144;
#endif

// ---------------- access patterns ----------------
static inline __attribute__((always_inline)) uint64_t read_block(const char *a, size_t distance,
                                                                 int streams) {
    uint64_t s = 0;
    for (size_t i = 0; i < distance; i += 8) {
        if (streams & STREAM_A) s += load(a + i);
        if (streams & STREAM_B) s += load(a + i + distance);
    }
    return s;
}
static inline uint64_t read_block_of(const char *a, const params_t *p) {
    if (p->streams == STREAM_A) return read_block(a, p->distance, STREAM_A);
    if (p->streams == STREAM_B) return read_block(a, p->distance, STREAM_B);
    return read_block(a, p->distance, BOTH_STREAMS);
}

// Returns the number of cache lines read.
static NO_INLINE size_t run_blocks(const params_t *p) {
    const char *start = buffer + p->offset;
    const size_t lines_per_block = p->distance / LINE * (p->streams == BOTH_STREAMS ? 2 : 1);
    const size_t blocks = min_size(lines_per_case / lines_per_block, BUFFER_BYTES / p->period);
    uint64_t s = 0;
    if (!p->hop)
        for (size_t b = 0; b < blocks; b++)
            s += read_block_of(start + b * p->period, p);
    else
        for (size_t w = 0; w < blocks * p->period; w += p->window)
            for (size_t first = 0; first < p->hop; first += p->period)
                for (size_t x = first; x < p->window; x += p->hop)
                    s += read_block_of(start + w + x, p);
    sink += s;
    return blocks * lines_per_block;
}

// Mean time in ns of the first load of the timed line. All other loads run as in the gate.
static NO_INLINE double run_position(const params_t *p, size_t *samples) {
    const size_t lines = p->distance / LINE;
    const size_t blocks = min_size(lines_per_case / (2 * lines), BUFFER_BYTES / p->period);
    uint64_t s = 0, total = 0;
    for (size_t b = 0; b < blocks; b++) {
        const char *a = buffer + p->offset + b * p->period;
        for (size_t line = 0; line < lines; line++, a += LINE) {
            size_t i = 0;
            if (line == (size_t)p->timed_line) {
                const char *timed = p->timed_stream == STREAM_A ? a : a + p->distance;
                if (p->timed_stream == STREAM_B) s += load(a);
                const uint64_t t0 = ticks();
                s += load(timed);
                total += ticks() - t0;
                if (p->timed_stream == STREAM_A) s += load(a + p->distance);
                i = 8;
            }
            for (; i < LINE; i += 8) {
                s += load(a + i);
                s += load(a + i + p->distance);
            }
        }
    }
    sink += s;
    *samples = blocks;
    return (double)total * ns_per_tick / (double)blocks;
}

// ---------------- the Rx gate with reordered blocks ----------------
static void apply_rx_pairs(float *state, int kernel, size_t first, size_t pairs, size_t stride) {
    static const float rx[8] = {0.8f, 0, 0, -0.6f, 0, -0.6f, 0.8f, 0};
#if HAVE_RVV
    if (kernel == K_RVV) {
        mat_rvv(state, rx, first, pairs, stride, 0, stride);
        return;
    }
#endif
    mat_scalar(state, rx, first, pairs, stride, 0, stride);
}
static NO_INLINE size_t run_gate(const params_t *p, float *state, int n) {
    const size_t bytes = (size_t)8 << n, stride = p->distance / 8; // in amplitudes
    if (!p->hop)
        apply_rx_pairs(state, p->kernel, 0, (size_t)1 << (n - 1), stride);
    else
        for (size_t w = 0; w < bytes; w += p->window)
            for (size_t first = 0; first < p->hop; first += p->period)
                for (size_t x = first; x < p->window; x += p->hop)
                    apply_rx_pairs(state, p->kernel, (w + x) / 8, stride, stride);
    return bytes / LINE;
}
// The block order must not change a single bit of the result.
static int gate_orders_agree(const params_t *p) {
    const int n = 18;
    const size_t bytes = (size_t)8 << n;
    float *ordinary = malloc(bytes), *reordered = malloc(bytes);
    for (size_t i = 0; i < bytes / sizeof(float); i++)
        ordinary[i] = reordered[i] = (float)rand() / (float)RAND_MAX - 0.5f;
    params_t reference = *p;
    reference.hop = 0;
    run_gate(&reference, ordinary, n);
    run_gate(p, reordered, n);
    const int equal = !memcmp(ordinary, reordered, bytes);
    free(ordinary);
    free(reordered);
    return equal;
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
    if (!p.streams) p.streams = BOTH_STREAMS;
    cases[case_count++] = p;
}

static int build_cases(const char *test) {
    if (!strcmp(test, "order")) {
        for (size_t d = 512; d <= 4 * KIB; d *= 2)
            for (size_t window = 64 * KIB; window <= 1024 * KIB; window *= 4)
                for (size_t hop = 2 * d; hop <= 32 * KIB; hop *= 2)
                    add_case((params_t){.distance = d,
                                        .period = 2 * d,
                                        .hop = hop,
                                        .window = window,
                                        // q9 needs this offset, or the prefetcher stops
                                        .offset = d == 4 * KIB ? 4 * KIB : 0});
    } else if (!strcmp(test, "period")) {
        for (size_t d = 1 * KIB; d <= 2 * KIB; d *= 2) {
            for (size_t period = 2 * d; period <= 12 * KIB; period += KIB)
                add_case((params_t){.distance = d, .period = period});
            add_case((params_t){.distance = d, .period = 16 * KIB});
        }
    } else if (!strcmp(test, "streams")) {
        for (size_t d = 512; d <= 2 * KIB; d *= 2)
            for (size_t period = 2 * d; period <= 16 * KIB; period *= 2)
                for (int streams = STREAM_A; streams <= BOTH_STREAMS; streams++)
                    add_case((params_t){.distance = d, .period = period, .streams = streams});
    } else if (!strcmp(test, "offset")) {
        for (size_t d = 1 * KIB; d <= 2 * KIB; d *= 2)
            for (size_t offset = 0; offset < 8 * KIB; offset += 512)
                add_case((params_t){.distance = d, .period = 2 * d, .offset = offset});
    } else if (!strcmp(test, "position")) {
        for (size_t d = 512; d <= 2 * KIB; d *= 2)
            for (int sparse = 0; sparse <= 1; sparse++)
                for (int stream = STREAM_A; stream <= STREAM_B; stream++)
                    for (int line = 0; line < (int)(d / LINE); line++)
                        add_case((params_t){.distance = d,
                                            .period = sparse ? 8 * KIB : 2 * d,
                                            .timed_stream = stream,
                                            .timed_line = line});
    } else if (!strcmp(test, "gate")) {
        for (int kernel = K_SCALAR; kernel <= HAVE_RVV; kernel++)
            for (size_t d = 512; d <= 4 * KIB; d *= 2) {
                const params_t gate = {.distance = d,
                                       .period = 2 * d,
                                       .kernel = kernel,
                                       .offset = d == 4 * KIB ? 4 * KIB : 0};
                add_case(gate);
                for (size_t window = 64 * KIB; window <= 1024 * KIB; window *= 4)
                    for (size_t hop = 2 * d; hop <= 16 * KIB; hop *= 2) {
                        params_t reordered = gate;
                        reordered.window = window;
                        reordered.hop = hop;
                        add_case(reordered);
                    }
            }
    } else
        return 0;
    return 1;
}
static void shuffle_cases(void) {
    for (int i = case_count - 1; i > 0; i--) {
        const int k = rand() % (i + 1);
        const params_t x = cases[i];
        cases[i] = cases[k];
        cases[k] = x;
    }
}

int main(int argc, char **argv) {
    int reps = 3, option;
    unsigned seed = 1;
    const char *test = "", *events = "";
    while ((option = getopt(argc, argv, "t:r:s:e:")) != -1)
        switch (option) {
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
                "usage: %s -t order|period|streams|offset|position|gate [-r reps] [-s seed] "
                "[-e events]\n",
                argv[0]);
        return 1;
    }
    omp_set_num_threads(1);
    srand(seed);
    // twice the buffer size leaves room for offsets and for the last block
    buffer = (char *)alloc_state(BUFFER_LOG2_AMPLITUDES + 1, 0, 0);
    flush_buffer = (char *)alloc_state(20, 0, 0);
    // touches every page that is read; the values are valid amplitudes for the gate test
    for (size_t i = 0; i < (BUFFER_BYTES + 64 * KIB) / sizeof(float); i++)
        ((float *)buffer)[i] = 5e-4f;
    memset(flush_buffer, 1, 8u << 20);
    calibrate_ticks();
    shuffle_cases();
    const int is_position = !strcmp(test, "position"), is_gate = !strcmp(test, "gate");
    for (int x = 0; is_gate && x < case_count; x++)
        if (!gate_orders_agree(&cases[x])) {
            fprintf(stderr, "the reordered gate gives a different state\n");
            return 1;
        }
    if (*events && !is_position) pmu_open(events);

    printf("test,distance_bytes,period_bytes,hop_bytes,window_bytes,offset_bytes,streams,"
           "timed_stream,timed_line,kernel,reps,units,ns_per_unit,ns_per_unit_min,ns_per_unit_max");
    for (int k = 0; k < pmu_count; k++)
        printf(",%s_per_unit", pmu_name[k]);
    printf(",multiplexed\n");

    double *time_ns = malloc(reps * sizeof *time_ns), *counts[MAX_EVENTS];
    for (int k = 0; k < MAX_EVENTS; k++)
        counts[k] = malloc(reps * sizeof(double));
    load_monitor_start();
    for (int x = 0; x < case_count; x++) {
        const params_t *p = &cases[x];
        size_t units = 0;
        int multiplexed = 0;
#ifdef TRACE
        fprintf(stderr,
                "case %s distance=%zu period=%zu hop=%zu window=%zu offset=%zu streams=%d\n", test,
                p->distance, p->period, p->hop, p->window, p->offset, p->streams);
#endif
        for (int r = 0; r < reps; r++) {
            flush_caches();
            if (is_position) {
                time_ns[r] = run_position(p, &units);
                continue;
            }
            pmu_start();
            const double t0 = now_s();
            units = is_gate ? run_gate(p, (float *)(buffer + p->offset), GATE_LOG2_AMPLITUDES)
                            : run_blocks(p);
            time_ns[r] = (now_s() - t0) * 1e9 / (double)units;
            pmu_stop();
            pmu_collect();
            multiplexed |= pmu_multiplexed;
            for (int k = 0; k < pmu_count; k++)
                counts[k][r] = pmu_total[k] < 0 ? -1 : pmu_total[k] / (double)units;
        }
        const double median_ns = median(time_ns, reps); // sorts time_ns
        printf("%s,%zu,%zu,%zu,%zu,%zu,%s,%s,%d,%s,%d,%zu,%.3f,%.3f,%.3f", test, p->distance,
               p->period, p->hop, p->window, p->offset, STREAM_NAMES[p->streams],
               STREAM_NAMES[p->timed_stream], p->timed_line,
               is_gate ? KERNEL_NAMES[p->kernel] : "-", reps, units, median_ns, time_ns[0],
               time_ns[reps - 1]);
        for (int k = 0; k < pmu_count; k++)
            printf(",%.5f", median(counts[k], reps));
        printf(",%d\n", multiplexed);
        fflush(stdout);
    }
    load_monitor_report();
    return 0;
}
