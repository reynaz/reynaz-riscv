// ddrbw.h - SpacemiT K1 DDR bant genisligi monitoru (/dev/ddr_bw) icin kullanici alani yardimcisi.
//
// Kernel surucusu: drivers/soc/spacemit/ddr-bw/spacemit_ddrbw.c ("spacemit-ddraxi-mon",
// aygit c0058500.ddraxi_mon). Surucu iki ayri sayac grubu acar:
//   1) Bellek denetleyicisi (DDRC) perf sayaclari: saat cycle, mesgul cycle, DDR okuma+yazma
//      komut sayisi. Bayt = komut x burst uzunlugu (genelde 64 B). -> TUM sistemin DRAM trafigi
//   2) AXI port monitorleri: her bellek portu / master icin okunan ve yazilan bayt (16 B birim).
//      Indeks 4 = "CPU" (port 0, master 0) -> SADECE CPU kumesinin DRAM'den okudugu / yazdigi bayt
//
// Kullanim (surucu davranisi, kaynaktan):
//   open()            sayaclari sifirlar
//   read()  1. kez    sayaclari acar, veri dondurmez (priming)
//   read()  sonraki   son read()'den bu yana farki hesaplar (ddrbw_info)
//   ioctl(fd, 0, p)   son read()'in port/master bazli sonuclarini kopyalar (20 x aximon_info)
//   close()           monitorleri kapatir
// Not: ayni jiffy icinde iki read() yapilirsa surucu guncellemez; bu yuzden pencereler >=10 ms.
// Not: AXI sayaclari 32 bit; ~6 GB/s'de ~11 s'de tasar -> pencereler <5 s tutulmali.
#ifndef DDRBW_USER_H
#define DDRBW_USER_H

#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <time.h>
#include <errno.h>
#include <sys/ioctl.h>

#define DDRBW_DEV  "/dev/ddr_bw"
#define DDRBW_NMON 20          // 4 port + 15 master + LCD
#define DDRBW_CPU  4           // master_name[4] = "CPU"

struct ddrbw_info {            // kernel struct ddrbw_info ile ayni duzen (rv64)
    uint64_t last_poll, clk_cycle, busy_cycle, cmd_number;
    int32_t  port_num, total_num;
    uint32_t ovfl_threshold;
    unsigned long throughput;  // MiB/s (komut x burst / sure)
    unsigned long p0_r_thpt, p0_w_thpt, p0_thpt;
    unsigned long total_time;  // ms (jiffy cozunurlugu)
    unsigned long busy_time, current_frequency;
};

struct aximon_info {           // kernel struct aximon_info ile ayni duzen
    uint32_t mid, port_id, id, single_master;
    int64_t  rd_bytes, wr_bytes;   // 16 B birim (surucu bw_fixed=16 ile carpar)
    uint64_t max_rd, max_wr, avr_rd, avr_wr;
    uint64_t rd_reqs, wr_reqs;
    uint64_t wr_thpt, rd_thpt, byte_thpt, req_thpt;
    char     name[10];
};

typedef struct {
    double t_s;                 // pencere suresi (kendi saatimiz)
    double ddr_bytes;           // DDRC: tum sistem, komut x burst
    double cmd;                 // DDRC komut sayisi
    double cpu_rd, cpu_wr;      // AXI: CPU master okuma / yazma bayt
    double all_rd, all_wr;      // AXI: 4 portun toplami (tum masterlar)
} ddrbw_win;

static int    ddrbw_fd = -1;
static int    ddrbw_burst = 0;  // DDRC komut basina bayt (ilk dolu pencereden cikarilir)
static double ddrbw_t_last;
static struct aximon_info ddrbw_mon[DDRBW_NMON];

static double ddrbw_now(void) {
    struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec + ts.tv_nsec * 1e-9;
}

// Ham okuma: ddrbw_info + port/master tablosu. 0 = tamam.
static int ddrbw_raw(struct ddrbw_info *bi) {
    memset(bi, 0, sizeof *bi);
    if (read(ddrbw_fd, bi, sizeof *bi) < 0) return -1;
    memset(ddrbw_mon, 0, sizeof ddrbw_mon);
    if (ioctl(ddrbw_fd, 0, ddrbw_mon) < 0) return -1;
    return 0;
}

// Pencereyi baslat: onceki sayac farklarini at.
static void ddrbw_begin(void) {
    struct ddrbw_info bi;
    usleep(10000);              // farkli jiffy garantisi
    ddrbw_raw(&bi);
    ddrbw_t_last = ddrbw_now();
}

// Pencereyi kapat: son ddrbw_begin()/ddrbw_end()'den bu yana trafik.
static ddrbw_win ddrbw_end(void) {
    struct ddrbw_info bi;
    ddrbw_win w; memset(&w, 0, sizeof w);
    usleep(10000);
    double t = ddrbw_now();
    ddrbw_raw(&bi);
    w.t_s = t - ddrbw_t_last; ddrbw_t_last = t;
    w.cmd = (double)(uint32_t)bi.cmd_number;
    if (!ddrbw_burst && w.cmd > 1e5 && bi.total_time > 0) {
        // throughput = cmd*burst*1000/ms >> 20  ->  burst'u geri hesapla, 2'nin kuvvetine yuvarla
        double est = (double)bi.throughput * 1048576.0 * bi.total_time / 1000.0 / w.cmd;
        int b = 16; while (b < 256 && est > b * 1.4) b *= 2;
        ddrbw_burst = b;
    }
    w.ddr_bytes = w.cmd * (ddrbw_burst ? ddrbw_burst : 64);
    w.cpu_rd = 16.0 * (double)ddrbw_mon[DDRBW_CPU].rd_bytes;
    w.cpu_wr = 16.0 * (double)ddrbw_mon[DDRBW_CPU].wr_bytes;
    for (int p = 0; p < 4; p++) {
        w.all_rd += 16.0 * (double)ddrbw_mon[p].rd_bytes;
        w.all_wr += 16.0 * (double)ddrbw_mon[p].wr_bytes;
    }
    return w;
}

// Ac + priming. 0 = tamam, <0 = hata (mesaj stderr'e).
static int ddrbw_open(void) {
    ddrbw_fd = open(DDRBW_DEV, O_RDONLY);
    if (ddrbw_fd < 0) {
        fprintf(stderr, "ddrbw: %s acilamadi: %s\n", DDRBW_DEV, strerror(errno));
        return -1;
    }
    struct ddrbw_info bi;
    ddrbw_raw(&bi);             // 1. read: sayaclari acar
    usleep(20000);
    ddrbw_raw(&bi);             // 2. read: baslangic degerlerini kaydeder (cop fark)
    ddrbw_t_last = ddrbw_now();
    return 0;
}

static void ddrbw_close(void) { if (ddrbw_fd >= 0) close(ddrbw_fd); ddrbw_fd = -1; }

#endif
