// ddrbw_mon.c - /dev/ddr_bw ile DRAM trafigini olcer.
//
// Modlar:
//   ddrbw_mon probe            port/master tablosu (CPU satirinin dogru yerde oldugunu gormek icin)
//   ddrbw_mon calib [MiB]      bilinen trafik: MiB'lik tamponu 4 kez OKU, sonra 4 kez YAZ;
//                              beklenen ile sayacin gordugunu karsilastirir (sayac dogrulamasi)
//   ddrbw_mon idle <saniye>    bos sistemin arka plan trafigi
//   ddrbw_mon run <komut...>   komutu calistirir, 200 ms'de bir ornekler, zaman serisi + toplam yazar
//                              (komutun stdout'u stderr'e yonlendirilir, .log'a duser)
//
// Derleme: gcc -O2 round_d_dram_bw/src/ddrbw_mon.c -o bin/ddrbw_mon
#define _GNU_SOURCE
#include <stdlib.h>
#include <signal.h>
#include <sys/wait.h>
#include "ddrbw.h"

static void print_ports(void) {
    printf("# idx,name,port_id,mid,rd_MB,wr_MB\n");
    for (int i = 0; i < DDRBW_NMON; i++)
        printf("# %d,%.9s,%u,%u,%.1f,%.1f\n", i, ddrbw_mon[i].name, ddrbw_mon[i].port_id,
               ddrbw_mon[i].mid, 16e-6 * ddrbw_mon[i].rd_bytes, 16e-6 * ddrbw_mon[i].wr_bytes);
}

static void row(const char *tag, ddrbw_win w, double exp_rd, double exp_wr) {
    printf("%s,%.3f,%.1f,%.1f,%.1f,%.1f,%.1f,%.3f,%.3f,%.3f,%.1f,%.1f,%d\n", tag, w.t_s,
           w.ddr_bytes / 1e6, w.cpu_rd / 1e6, w.cpu_wr / 1e6, w.all_rd / 1e6, w.all_wr / 1e6,
           w.ddr_bytes / w.t_s / 1e9, w.cpu_rd / w.t_s / 1e9, (w.cpu_rd + w.cpu_wr) / w.t_s / 1e9,
           exp_rd / 1e6, exp_wr / 1e6, ddrbw_burst);
    fflush(stdout);
}
#define HDR "tag,sec,ddrc_MB,cpu_rd_MB,cpu_wr_MB,allports_rd_MB,allports_wr_MB,ddrc_GBps,cpu_rd_GBps,cpu_rdwr_GBps,expect_rd_MB,expect_wr_MB,burst_B\n"

int main(int argc, char **argv) {
    if (argc < 2) { fprintf(stderr, "kullanim: %s probe|calib [MiB]|idle <s>|run <komut...>\n", argv[0]); return 1; }
    if (ddrbw_open() < 0) return 2;

    if (!strcmp(argv[1], "probe")) {
        ddrbw_begin(); usleep(300000); ddrbw_win w = ddrbw_end();
        printf(HDR); row("probe_idle", w, 0, 0); print_ports();
    }
    else if (!strcmp(argv[1], "calib")) {
        size_t mib = argc > 2 ? (size_t)atol(argv[2]) : 256;
        size_t n = mib * 1048576 / 8;
        uint64_t *buf = aligned_alloc(64, n * 8);
        if (!buf) { fprintf(stderr, "bellek yok\n"); return 1; }
        for (size_t i = 0; i < n; i++) buf[i] = i;         // sayfalari onceden bagla
        printf(HDR);
        volatile uint64_t sink = 0;
        const int P = 4;
        ddrbw_begin();
        for (int p = 0; p < P; p++) { uint64_t s = 0; for (size_t i = 0; i < n; i++) s += buf[i]; sink += s; }
        ddrbw_win w = ddrbw_end();
        row("calib_read", w, (double)P * n * 8, 0);
        print_ports();
        ddrbw_begin();
        for (int p = 0; p < P; p++) for (size_t i = 0; i < n; i++) buf[i] = i ^ (uint64_t)p ^ sink;
        w = ddrbw_end();
        row("calib_write", w, (double)P * n * 8 /* write-allocate okumasi */, (double)P * n * 8);
        ddrbw_begin();
        for (int p = 0; p < P; p++) for (size_t i = 0; i < n; i++) buf[i] += 1;   // oku+yaz
        w = ddrbw_end();
        row("calib_rmw", w, (double)P * n * 8, (double)P * n * 8);
        free(buf);
    }
    else if (!strcmp(argv[1], "idle")) {
        double s = argc > 2 ? atof(argv[2]) : 2;
        printf(HDR);
        ddrbw_begin(); usleep((useconds_t)(s * 1e6)); row("idle", ddrbw_end(), 0, 0);
    }
    else if (!strcmp(argv[1], "run") && argc > 2) {
        printf(HDR);
        ddrbw_begin();
        pid_t pid = fork();
        if (pid == 0) { dup2(2, 1); execvp(argv[2], argv + 2); perror("exec"); _exit(127); }
        ddrbw_win tot; memset(&tot, 0, sizeof tot);
        int st = 0, k = 0;
        char tag[32];
        for (;;) {
            usleep(190000);                    // ddrbw_end ~10 ms ekler -> ~200 ms ornek
            pid_t r = waitpid(pid, &st, WNOHANG);
            ddrbw_win w = ddrbw_end();
            snprintf(tag, sizeof tag, "t%04d", k++);
            row(tag, w, 0, 0);
            tot.t_s += w.t_s; tot.ddr_bytes += w.ddr_bytes; tot.cmd += w.cmd;
            tot.cpu_rd += w.cpu_rd; tot.cpu_wr += w.cpu_wr; tot.all_rd += w.all_rd; tot.all_wr += w.all_wr;
            if (r == pid) break;
        }
        row("TOTAL", tot, 0, 0);
        ddrbw_close();
        return WIFEXITED(st) ? WEXITSTATUS(st) : 1;
    }
    else { fprintf(stderr, "bilinmeyen mod\n"); return 1; }
    ddrbw_close();
    return 0;
}
