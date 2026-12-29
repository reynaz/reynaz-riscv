// bench_utils.h - memory allocation, timing, CPU use of other processes, per-thread PMU counters.
#ifndef BENCH_UTILS_H
#define BENCH_UTILS_H
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <time.h>
#include <unistd.h>
#include <omp.h>
#include <sys/mman.h>
#include <sys/ioctl.h>
#include <sys/syscall.h>
#include <sys/resource.h>
#include <linux/perf_event.h>

static double now_s(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec + t.tv_nsec * 1e-9;
}
static int compare_doubles(const void *a, const void *b) {
    double x = *(const double *)a, y = *(const double *)b;
    return (x > y) - (x < y);
}
static double median(double *x, int n) {
    qsort(x, n, sizeof *x, compare_doubles);
    return n & 1 ? x[n / 2] : 0.5 * (x[n / 2 - 1] + x[n / 2]);
}
// The page size is chosen explicitly: 4 KiB (default) or 2 MiB. The array starts at a 2 MiB
// aligned address plus `offset` bytes.
static float *alloc_state(int n, int huge, size_t offset) {
    size_t b = ((size_t)8 << n) + offset, H = 2u << 20;
    char *p = mmap(0, b + H, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (p == MAP_FAILED) {
        perror("mmap");
        exit(1);
    }
    p = (char *)(((uintptr_t)p + H - 1) & ~(uintptr_t)(H - 1));
    madvise(p, b, huge ? MADV_HUGEPAGE : MADV_NOHUGEPAGE);
    return (float *)(p + offset);
}

// CPU time used by other processes = busy time of the whole board - our own CPU time.
static double system_busy_s(void) {
    unsigned long long u, n, s, id, io, irq, sirq, st;
    FILE *f = fopen("/proc/stat", "r");
    if (!f) return 0;
    int k = fscanf(f, "cpu %llu %llu %llu %llu %llu %llu %llu %llu", &u, &n, &s, &id, &io, &irq,
                   &sirq, &st);
    fclose(f);
    return k == 8 ? (double)(u + n + s + irq + sirq + st) / sysconf(_SC_CLK_TCK) : 0;
}
static double own_cpu_s(void) {
    struct rusage r;
    getrusage(RUSAGE_SELF, &r);
    return r.ru_utime.tv_sec + r.ru_stime.tv_sec + 1e-6 * (r.ru_utime.tv_usec + r.ru_stime.tv_usec);
}
static double load_t0, load_busy0, load_own0;
static void load_monitor_start(void) {
    load_t0 = now_s();
    load_busy0 = system_busy_s();
    load_own0 = own_cpu_s();
}
static void load_monitor_report(void) { // 100 = other processes keep one core fully busy
    double w = now_s() - load_t0, d = (system_busy_s() - load_busy0) - (own_cpu_s() - load_own0);
    printf("# other_cpu_percent,%.1f,elapsed_s,%.2f\n", 100.0 * d / w, w);
}

// ---- PMU counters: each OpenMP thread opens its own set and the sum is reported (user mode only).
// The event list looks like "cycles,instr,0xb8,0xb9".
#define MAX_EVENTS 8
#define MAX_THREADS 64
static int pmu_count, pmu_fd[MAX_THREADS][MAX_EVENTS], pmu_multiplexed;
static char pmu_name[MAX_EVENTS][24];
static double pmu_total[MAX_EVENTS];

static void pmu_open(const char *list) {
    char buf[256];
    snprintf(buf, sizeof buf, "%s", list);
    uint32_t type[MAX_EVENTS];
    uint64_t config[MAX_EVENTS];
    int n = 0;
    for (char *p = strtok(buf, ","); p && n < MAX_EVENTS; p = strtok(NULL, ",")) {
        if (!strcmp(p, "cycles")) {
            type[n] = PERF_TYPE_HARDWARE;
            config[n] = PERF_COUNT_HW_CPU_CYCLES;
        } else if (!strcmp(p, "instr")) {
            type[n] = PERF_TYPE_HARDWARE;
            config[n] = PERF_COUNT_HW_INSTRUCTIONS;
        } else {
            type[n] = PERF_TYPE_RAW;
            config[n] = strtoull(p, NULL, 0);
        }
        snprintf(pmu_name[n++], sizeof pmu_name[0], "%s", p);
    }
    int failed = 0;
#pragma omp parallel reduction(+ : failed)
    for (int k = 0; k < n; k++) {
        struct perf_event_attr a;
        memset(&a, 0, sizeof a);
        a.size = sizeof a;
        a.type = type[k];
        a.config = config[k];
        a.disabled = 1;
        a.exclude_kernel = 1;
        a.exclude_hv = 1;
        a.read_format = PERF_FORMAT_TOTAL_TIME_ENABLED | PERF_FORMAT_TOTAL_TIME_RUNNING;
        int fd = (int)syscall(SYS_perf_event_open, &a, 0, -1, -1, 0);
        pmu_fd[omp_get_thread_num()][k] = fd;
        if (fd < 0) failed++;
    }
    if (failed)
        fprintf(stderr,
                "WARNING: %d counters could not be opened, their values are written as -1\n",
                failed);
    pmu_count = n;
}
static void pmu_start(void) { // called by every thread inside a parallel region
    int t = omp_get_thread_num();
    for (int k = 0; k < pmu_count; k++)
        if (pmu_fd[t][k] >= 0) {
            ioctl(pmu_fd[t][k], PERF_EVENT_IOC_RESET, 0);
            ioctl(pmu_fd[t][k], PERF_EVENT_IOC_ENABLE, 0);
        }
}
static void pmu_stop(void) {
    int t = omp_get_thread_num();
    for (int k = 0; k < pmu_count; k++)
        if (pmu_fd[t][k] >= 0) ioctl(pmu_fd[t][k], PERF_EVENT_IOC_DISABLE, 0);
}
static void pmu_collect(void) { // called from serial code
    pmu_multiplexed = 0;
    for (int k = 0; k < pmu_count; k++) {
        pmu_total[k] = 0;
        for (int t = 0; t < omp_get_max_threads(); t++) {
            uint64_t r[3] = {0, 0, 0};
            if (pmu_fd[t][k] < 0 || read(pmu_fd[t][k], r, sizeof r) != sizeof r || !r[2]) {
                pmu_total[k] = -1;
                break;
            }
            if (r[2] < r[1])
                pmu_multiplexed = 1; // the counter was shared, the value is an estimate
            pmu_total[k] += (double)r[0] * r[1] / r[2];
        }
    }
}
#endif
