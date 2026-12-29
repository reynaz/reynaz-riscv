// ddr_monitor.h - user-space helper for the SpacemiT K1 DDR bandwidth monitor (/dev/ddr_bw).
//
// Kernel driver: drivers/soc/spacemit/ddr-bw/spacemit_ddrbw.c ("spacemit-ddraxi-mon", device
// c0058500.ddraxi_mon). It exposes two independent groups of counters:
//   1) Memory controller (DDRC): clock cycles, busy cycles and the number of DDR read + write
//      commands. Bytes = commands x burst length (usually 64 B) -> DRAM traffic of the WHOLE system
//   2) AXI port monitors: bytes read and written per memory port / master (units of 16 B).
//      Index 4 = "CPU" (port 0, master 0) -> traffic of the CPU clusters only
//
// Driver behaviour (from its source):
//   open()            resets the counters
//   first read()      enables the counters and returns no data (priming)
//   later read()s     compute the difference since the previous read() (ddrbw_info)
//   ioctl(fd, 0, p)   copies the per port/master results of the last read() (20 x aximon_info)
//   close()           disables the monitors
// Two read()s within one jiffy do not update the values, so windows are at least 10 ms long.
// The AXI counters are 32 bit and overflow after ~11 s at ~6 GB/s, so windows must stay below 5 s.
//
// SAFETY (from the driver source): only ONE program may open the device at a time, and it must
// read it at least once after opening. Otherwise the driver can free the same memory twice on
// close and crash the board. This is why a lock file is taken and signals are blocked below.
#ifndef DDR_MONITOR_H
#define DDR_MONITOR_H

#include <signal.h>
#include <sys/file.h>

#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <time.h>
#include <errno.h>
#include <sys/ioctl.h>

#define DDRBW_DEV "/dev/ddr_bw"
#define DDRBW_NMON 20 // 4 port + 15 master + LCD
#define DDRBW_CPU 4   // master_name[4] = "CPU"

struct ddrbw_info { // same layout as the kernel struct (rv64)
    uint64_t last_poll, clk_cycle, busy_cycle, cmd_number;
    int32_t port_num, total_num;
    uint32_t ovfl_threshold;
    unsigned long throughput; // MiB/s (commands x burst / time)
    unsigned long p0_r_thpt, p0_w_thpt, p0_thpt;
    unsigned long total_time; // ms (jiffy resolution)
    unsigned long busy_time, current_frequency;
};

struct aximon_info { // same layout as the kernel struct
    uint32_t mid, port_id, id, single_master;
    int64_t rd_bytes, wr_bytes; // units of 16 B (the driver multiplies by bw_fixed=16)
    uint64_t max_rd, max_wr, avr_rd, avr_wr;
    uint64_t rd_reqs, wr_reqs;
    uint64_t wr_thpt, rd_thpt, byte_thpt, req_thpt;
    char name[10];
};

typedef struct {
    double t_s;            // window length (our own clock)
    double ddr_bytes;      // DDRC: whole system, commands x burst
    double cmd;            // DDRC command count
    double cpu_rd, cpu_wr; // AXI: bytes read / written by the CPU master
    double all_rd, all_wr; // AXI: sum over the 4 ports (all masters)
} ddrbw_win;

static int ddrbw_fd = -1;
static int ddrbw_burst = 0; // bytes per DDRC command (derived from the first busy window)
static double ddrbw_t_last;
static struct aximon_info ddrbw_mon[DDRBW_NMON];

static double ddrbw_now(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec + ts.tv_nsec * 1e-9;
}

// Raw read: ddrbw_info + port/master table. Returns 0 on success.
#ifdef FAKE_DDR // off-board test: traffic declared by the program instead of the counter
static double fake_read, fake_write;
#define FAKE_TRAFFIC(r, w) (fake_read += (r), fake_write += (w))
static int ddrbw_raw(struct ddrbw_info *bi) {
    memset(bi, 0, sizeof *bi);
    memset(ddrbw_mon, 0, sizeof ddrbw_mon);
    strcpy(ddrbw_mon[DDRBW_CPU].name, "CPU");
    ddrbw_mon[DDRBW_CPU].rd_bytes = ddrbw_mon[0].rd_bytes = (int64_t)(fake_read / 16);
    ddrbw_mon[DDRBW_CPU].wr_bytes = ddrbw_mon[0].wr_bytes = (int64_t)(fake_write / 16);
    fake_read = fake_write = 0;
    return 0;
}
#else
#define FAKE_TRAFFIC(r, w) ((void)0)
static int ddrbw_raw(struct ddrbw_info *bi) {
    memset(bi, 0, sizeof *bi);
    if (read(ddrbw_fd, bi, sizeof *bi) < 0) return -1;
    memset(ddrbw_mon, 0, sizeof ddrbw_mon);
    if (ioctl(ddrbw_fd, 0, ddrbw_mon) < 0) return -1;
    return 0;
}
#endif

// Start a window: discard the counts accumulated so far.
static void ddrbw_begin(void) {
    struct ddrbw_info bi;
    usleep(10000); // make sure we are in a different jiffy
    ddrbw_raw(&bi);
    ddrbw_t_last = ddrbw_now();
}

// End a window: traffic since the last ddrbw_begin() or ddrbw_end().
static ddrbw_win ddrbw_end(void) {
    struct ddrbw_info bi;
    ddrbw_win w;
    memset(&w, 0, sizeof w);
    usleep(10000);
    double t = ddrbw_now();
    ddrbw_raw(&bi);
    w.t_s = t - ddrbw_t_last;
    ddrbw_t_last = t;
    w.cmd = (double)(uint32_t)bi.cmd_number;
    if (!ddrbw_burst && w.cmd > 1e5 && bi.total_time > 0) {
        // throughput = commands * burst * 1000 / ms >> 20 -> solve for burst, round to a power of 2
        double est = (double)bi.throughput * 1048576.0 * bi.total_time / 1000.0 / w.cmd;
        int b = 16;
        while (b < 256 && est > b * 1.4)
            b *= 2;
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

// Open and prime the device. Returns 0 on success, < 0 on error (message on stderr).
static int ddrbw_open(void) {
    struct ddrbw_info bi;
#ifndef FAKE_DDR
    int lock_fd = open("/tmp/ddr_bw.lock", O_RDWR | O_CREAT | O_CLOEXEC, 0666); // released at exit
    if (lock_fd < 0 || flock(lock_fd, LOCK_EX | LOCK_NB) < 0) {
        fprintf(stderr,
                "ddrbw: another measurement is using the counter, wait for it to finish.\n");
        return -1;
    }
    sigset_t all_signals, old_mask; // no Ctrl-C between open and the first read
    sigfillset(&all_signals);
    sigprocmask(SIG_BLOCK, &all_signals, &old_mask);
    ddrbw_fd = open(DDRBW_DEV, O_RDONLY | O_CLOEXEC);
    if (ddrbw_fd < 0) {
        fprintf(stderr, "ddrbw: cannot open %s: %s\n", DDRBW_DEV, strerror(errno));
        sigprocmask(SIG_SETMASK, &old_mask, NULL);
        return -1;
    }
    if (read(ddrbw_fd, &bi, sizeof bi) < 0) perror("ddrbw first read"); // enables the counters
    sigprocmask(SIG_SETMASK, &old_mask, NULL);
#endif
    usleep(20000);
    if (ddrbw_raw(&bi) < 0) {
        perror("ddrbw read/ioctl");
        return -1;
    } // starting values
    if (strcmp(ddrbw_mon[DDRBW_CPU].name, "CPU")) {
        fprintf(stderr, "ddrbw: row 4 is not named CPU ('%.9s'), unexpected driver version.\n",
                ddrbw_mon[DDRBW_CPU].name);
        return -1;
    }
    ddrbw_t_last = ddrbw_now();
    return 0;
}

static void ddrbw_close(void) {
    if (ddrbw_fd >= 0) close(ddrbw_fd);
    ddrbw_fd = -1;
}

#endif
