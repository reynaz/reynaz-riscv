// pmu_tara.c - X60'in raw PMU event kodlarini tarar ve her kodun ne saydigini
// bilinen is yukleriyle "parmak izi" cikararak tahmin etmeye yarar.
// Amac: Linux'un genel adlarla acamadigi L2 miss (ve varsa bellek trafigi)
// event'ini bulmak. Root gerekmez (perf_event_paranoid=2, sadece user space).
//
// Her kod icin 4 is yuku calistirilir ve sayilan deger yazilir:
//   L1  : 16 KB'lik pointer chase   (veri L1'de)
//   L2  : 256 KB'lik pointer chase  (veri L2'de, L1'de degil)
//   RAM : 64 MB'lik pointer chase   (veri RAM'de)
//   SEQ : 64 MB sirali okuma        (1 M cache line; prefetcher calisir)
// Chase is yuklerinde load sayisi = NL (varsayilan 2^20).
//
// Beklenen parmak izleri (yaklasik):
//   L1 miss        : L1~0,  L2~NL, RAM~NL
//   L2 access      : L1~0,  L2~NL, RAM~NL   (L1 miss ile ayni olabilir)
//   L2 miss/refill : L1~0,  L2~0,  RAM~NL,  SEQ~1M (prefetch dahilse)
//   bellek okuma   : L1~0,  L2~0,  RAM~NL,  SEQ~1M
//   load sayisi    : L1~NL, L2~NL, RAM~NL
//
// Derleme (kartta): gcc -O2 src/pmu_tara.c -o bin/pmu_tara
// Calistirma:       ./bin/pmu_tara [ilk_kod] [son_kod] [ek_kod_hex ...]
//                   varsayilan 0x00..0xff
// Cikti (CSV):      code,status,L1,L2,RAM,SEQ  (status: ok veya errno metni)

#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <errno.h>
#include <unistd.h>
#include <sched.h>
#include <sys/ioctl.h>
#include <sys/syscall.h>
#include <linux/perf_event.h>

#define LINE 64
typedef struct node { struct node *next; char pad[LINE - sizeof(void *)]; } node_t;
static long long NL = 1 << 20;
static volatile uintptr_t sink;
static volatile float fsink;

static uint64_t rs = 0x9E3779B97F4A7C15ULL;
static uint64_t rnd(void) { rs ^= rs << 13; rs ^= rs >> 7; rs ^= rs << 17; return rs; }

static node_t *make_chain(size_t bytes) {
    size_t n = bytes / LINE;
    node_t *b = aligned_alloc(4096, n * LINE);
    memset(b, 0, n * LINE);
    size_t *o = malloc(n * sizeof *o);
    for (size_t i = 0; i < n; i++) o[i] = i;
    for (size_t i = n - 1; i > 0; i--) { size_t j = rnd() % (i + 1); size_t t = o[i]; o[i] = o[j]; o[j] = t; }
    for (size_t i = 0; i < n; i++) b[o[i]].next = &b[o[(i + 1) % n]];
    free(o);
    return b;
}
static node_t *chase(node_t *p, long long n) {
    for (long long i = 0; i < n; i += 4) { p = p->next; p = p->next; p = p->next; p = p->next; }
    return p;
}

static node_t *c_l1, *c_l2, *c_ram;
static float *seqbuf; static size_t seqn;

static void run(int w) {
    switch (w) {
    case 0: sink = (uintptr_t)chase(c_l1, NL); break;
    case 1: sink = (uintptr_t)chase(c_l2, NL); break;
    case 2: sink = (uintptr_t)chase(c_ram, NL); break;
    case 3: { float s = 0; for (size_t i = 0; i < seqn; i += 16) s += seqbuf[i]; fsink = s; } break;
    }
}

static int open_ev(unsigned type, unsigned long long cfg) {
    struct perf_event_attr a; memset(&a, 0, sizeof a);
    a.size = sizeof a; a.type = type; a.config = cfg;
    a.disabled = 1; a.exclude_kernel = 1; a.exclude_hv = 1;
    return (int)syscall(SYS_perf_event_open, &a, 0, -1, -1, 0);
}
static long long measure(int fd, int w) {
    long long v = -1;
    run(w);                                   // isinma (cache durumunu sabitle)
    ioctl(fd, PERF_EVENT_IOC_RESET, 0);
    ioctl(fd, PERF_EVENT_IOC_ENABLE, 0);
    run(w);
    ioctl(fd, PERF_EVENT_IOC_DISABLE, 0);
    if (read(fd, &v, sizeof v) != sizeof v) v = -1;
    return v;
}
static void row(const char *label, unsigned type, unsigned long long cfg) {
    int fd = open_ev(type, cfg);
    if (fd < 0) { printf("%s,%s,,,,\n", label, strerror(errno)); fflush(stdout); return; }
    long long v[4];
    for (int w = 0; w < 4; w++) v[w] = measure(fd, w);
    close(fd);
    printf("%s,ok,%lld,%lld,%lld,%lld\n", label, v[0], v[1], v[2], v[3]);
    fflush(stdout);
}

int main(int argc, char **argv) {
    unsigned long long lo = argc > 1 ? strtoull(argv[1], 0, 0) : 0x00;
    unsigned long long hi = argc > 2 ? strtoull(argv[2], 0, 0) : 0xff;
    cpu_set_t s; CPU_ZERO(&s); CPU_SET(0, &s); sched_setaffinity(0, sizeof s, &s);

    c_l1 = make_chain(16 << 10);
    c_l2 = make_chain(256 << 10);
    c_ram = make_chain(64 << 20);
    seqn = (64 << 20) / sizeof(float);
    seqbuf = aligned_alloc(4096, seqn * sizeof(float));
    for (size_t i = 0; i < seqn; i++) seqbuf[i] = 1e-6f;

    fprintf(stderr, "pmu_tara: NL=%lld load/chase, SEQ=%zu line, kodlar 0x%llx..0x%llx\n",
            NL, seqn / 16, lo, hi);
    printf("code,status,L1,L2,RAM,SEQ\n");
    // Referans: Linux'un genel adlariyla acilabilenler (kalibrasyon)
    row("ref_cycles", PERF_TYPE_HARDWARE, PERF_COUNT_HW_CPU_CYCLES);
    row("ref_instr",  PERF_TYPE_HARDWARE, PERF_COUNT_HW_INSTRUCTIONS);
    row("ref_l1d_rd_acc", PERF_TYPE_HW_CACHE,
        PERF_COUNT_HW_CACHE_L1D | (PERF_COUNT_HW_CACHE_OP_READ << 8) | (PERF_COUNT_HW_CACHE_RESULT_ACCESS << 16));
    row("ref_l1d_rd_miss", PERF_TYPE_HW_CACHE,
        PERF_COUNT_HW_CACHE_L1D | (PERF_COUNT_HW_CACHE_OP_READ << 8) | (PERF_COUNT_HW_CACHE_RESULT_MISS << 16));
    row("ref_dtlb_rd_miss", PERF_TYPE_HW_CACHE,
        PERF_COUNT_HW_CACHE_DTLB | (PERF_COUNT_HW_CACHE_OP_READ << 8) | (PERF_COUNT_HW_CACHE_RESULT_MISS << 16));

    char label[32];
    for (unsigned long long c = lo; c <= hi; c++) {
        snprintf(label, sizeof label, "0x%llx", c);
        row(label, PERF_TYPE_RAW, c);
    }
    for (int i = 3; i < argc; i++) {                     // device tree'den gelen ek kodlar
        unsigned long long c = strtoull(argv[i], 0, 0);
        snprintf(label, sizeof label, "0x%llx", c);
        row(label, PERF_TYPE_RAW, c);
    }
    return 0;
}
