// lat_chase.c - Pointer-chasing ile bellek latency olcumu (L1 / L2 / RAM)
// ve "iki ayri L2" testi.
//
// Fikir: Her cache line'in basinda bir sonraki line'in adresi var; sira rastgele.
// Her load bir oncekinin sonucuna bagli oldugu icin miss'ler ust uste binemez,
// sira rastgele oldugu icin prefetcher desen bulamaz. Olculen sure / load sayisi
// = saf latency. Tampon boyutu verinin hangi seviyede durdugunu belirler.
//
// Modlar:
//   -m full : butun line'lar tamamen rastgele sirada (her adim TLB miss de olabilir)
//   -m page : 4 KB page'ler rastgele sirada, her page'in 64 line'i kendi icinde
//             rastgele (TLB miss'i ~64 load'da bire indirir; RAM latency'si icin)
// Tek cpu  (-c 0)   : boyut taramasi, bir thread.
// Iki cpu  (-c 0,4) : iki thread AYNI ANDA, her biri kendi tamponunda chase.
//             Ayni cluster (0,1) vs farkli cluster (0,4): toplam calisma alani
//             tek L2'ye (512 KB) sigmiyorsa ayni cluster'da latency artmali.
//
// Derleme (kartta): gcc -O2 -pthread src/lat_chase.c -o bin/lat_chase
// Ornek:            ./bin/lat_chase -m page -s 4 -S 262144 -c 0
//                   ./bin/lat_chase -m page -s 128 -S 1024 -c 0,4
// Cikti (CSV):      mode,cpus,thread,cpu,size_kb,loads,ns_per_load

#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <unistd.h>
#include <sched.h>
#include <pthread.h>
#include <time.h>

#define LINE 64
typedef struct node { struct node *next; char pad[LINE - sizeof(void *)]; } node_t;

static int mode_page = 1;
static long long min_kb = 4, max_kb = 262144;
static long long loads_min = 1 << 21;     // olcum basina en az load
static int reps = 3;                      // her boyut icin tekrar, medyan raporlanir

static uint64_t rng_state = 88172645463325252ULL;
static uint64_t rnd(void) {               // xorshift64
    rng_state ^= rng_state << 13; rng_state ^= rng_state >> 7; rng_state ^= rng_state << 17;
    return rng_state;
}
static void shuffle(size_t *a, size_t n) {
    for (size_t i = n - 1; i > 0; i--) { size_t j = rnd() % (i + 1); size_t t = a[i]; a[i] = a[j]; a[j] = t; }
}
static double now(void) {
    struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec + ts.tv_nsec * 1e-9;
}
static void pin(int cpu) {
    cpu_set_t s; CPU_ZERO(&s); CPU_SET(cpu, &s);
    if (sched_setaffinity(0, sizeof s, &s) != 0) perror("sched_setaffinity");
}

// nlines line'lik zincir kur; zincir kapali (son line ilkine baglanir)
static void build_chain(node_t *buf, size_t nlines) {
    size_t *ord = malloc(nlines * sizeof *ord);
    if (!mode_page || nlines < 64) {
        for (size_t i = 0; i < nlines; i++) ord[i] = i;
        shuffle(ord, nlines);
    } else {
        size_t npages = nlines / 64, k = 0;
        size_t *pg = malloc(npages * sizeof *pg), ln[64];
        for (size_t p = 0; p < npages; p++) pg[p] = p;
        shuffle(pg, npages);
        for (size_t p = 0; p < npages; p++) {
            for (int l = 0; l < 64; l++) ln[l] = l;
            shuffle(ln, 64);
            for (int l = 0; l < 64; l++) ord[k++] = pg[p] * 64 + ln[l];
        }
        free(pg);
    }
    for (size_t i = 0; i < nlines; i++) buf[ord[i]].next = &buf[ord[(i + 1) % nlines]];
    free(ord);
}

static node_t *chase(node_t *p, long long n) {
    for (long long i = 0; i < n; i += 8) {
        p = p->next; p = p->next; p = p->next; p = p->next;
        p = p->next; p = p->next; p = p->next; p = p->next;
    }
    return p;
}

static int cmpd(const void *a, const void *b) {
    double x = *(const double *)a, y = *(const double *)b; return (x > y) - (x < y);
}

// ---- iki thread modu ----
typedef struct { int cpu, tid; size_t bytes; double ns; pthread_barrier_t *bar; } targ_t;
static volatile uintptr_t sink;

static void *worker(void *v) {
    targ_t *a = v;
    pin(a->cpu);
    size_t nlines = a->bytes / LINE;
    node_t *buf = aligned_alloc(4096, nlines * LINE);   // first touch bu thread'de
    memset(buf, 0, nlines * LINE);
    build_chain(buf, nlines);
    long long n = loads_min > (long long)nlines ? loads_min : (long long)nlines;
    double r[16];
    for (int k = 0; k < reps; k++) {
        node_t *p = chase(buf, nlines);                  // isinma: zincir bir kez
        pthread_barrier_wait(a->bar);                    // iki thread ayni anda baslar
        double t0 = now();
        p = chase(p, n);
        r[k] = (now() - t0) * 1e9 / n;
        sink = (uintptr_t)p;
        pthread_barrier_wait(a->bar);
    }
    qsort(r, reps, sizeof r[0], cmpd);
    a->ns = r[reps / 2];
    free(buf);
    return NULL;
}

int main(int argc, char **argv) {
    int cpus[2] = {0, -1}, ncpu = 1, opt;
    char cpustr[32] = "0";
    while ((opt = getopt(argc, argv, "m:s:S:c:n:r:")) != -1) {
        switch (opt) {
        case 'm': mode_page = strcmp(optarg, "full") != 0; break;
        case 's': min_kb = atoll(optarg); break;
        case 'S': max_kb = atoll(optarg); break;
        case 'n': loads_min = atoll(optarg); break;
        case 'r': reps = atoi(optarg); if (reps < 1) reps = 1; if (reps > 15) reps = 15; break;
        case 'c':
            snprintf(cpustr, sizeof cpustr, "%s", optarg);
            ncpu = sscanf(optarg, "%d,%d", &cpus[0], &cpus[1]);
            break;
        default:
            fprintf(stderr, "kullanim: %s [-m full|page] [-s minKB] [-S maxKB] [-c cpu[,cpu]] [-n loads] [-r reps]\n", argv[0]);
            return 1;
        }
    }
    for (char *c = cpustr; *c; c++) if (*c == ',') *c = '|';
    fprintf(stderr, "lat_chase: mode=%s, %lld..%lld KB, cpu=%s, reps=%d\n",
            mode_page ? "page" : "full", min_kb, max_kb, cpustr, reps);
    printf("mode,cpus,thread,cpu,size_kb,loads,ns_per_load\n");

    // boyutlar: 2^k ve 1.5 * 2^k (basamaklari daha iyi gormek icin)
    for (long long kb = min_kb; kb <= max_kb; kb *= 2) {
        long long sizes[2] = {kb, kb + kb / 2};
        for (int z = 0; z < 2; z++) {
            long long skb = sizes[z];
            if (skb > max_kb || (z == 1 && kb / 2 == 0)) continue;
            size_t bytes = (size_t)skb * 1024;
            if (ncpu == 1) {
                pin(cpus[0]);
                size_t nlines = bytes / LINE;
                node_t *buf = aligned_alloc(4096, nlines * LINE);
                if (!buf) { fprintf(stderr, "bellek yok\n"); return 1; }
                memset(buf, 0, nlines * LINE);
                build_chain(buf, nlines);
                long long n = loads_min > (long long)nlines ? loads_min : (long long)nlines;
                double r[16];
                node_t *p = chase(buf, nlines);
                for (int k = 0; k < reps; k++) {
                    double t0 = now();
                    p = chase(p, n);
                    r[k] = (now() - t0) * 1e9 / n;
                }
                sink = (uintptr_t)p;
                qsort(r, reps, sizeof r[0], cmpd);
                printf("%s,%s,0,%d,%lld,%lld,%.2f\n", mode_page ? "page" : "full", cpustr, cpus[0], skb, n, r[reps / 2]);
                free(buf);
            } else {
                pthread_barrier_t bar; pthread_barrier_init(&bar, NULL, 2);
                pthread_t th[2]; targ_t a[2];
                for (int t = 0; t < 2; t++) {
                    a[t] = (targ_t){.cpu = cpus[t], .tid = t, .bytes = bytes, .bar = &bar};
                    pthread_create(&th[t], NULL, worker, &a[t]);
                }
                for (int t = 0; t < 2; t++) pthread_join(th[t], NULL);
                pthread_barrier_destroy(&bar);
                long long n = loads_min > (long long)(bytes / LINE) ? loads_min : (long long)(bytes / LINE);
                for (int t = 0; t < 2; t++)
                    printf("%s,%s,%d,%d,%lld,%lld,%.2f\n", mode_page ? "page" : "full", cpustr, t, cpus[t], skb, n, a[t].ns);
            }
            fflush(stdout);
        }
    }
    return 0;
}
