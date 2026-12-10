#!/usr/bin/env python3
"""ozet_cikar.py - gem5 m5out klasorlerinden q basina ozet tablo uretir.

Her calistirmanin stats.txt'si butun programi (baslatma + gate) kapsar; ayni
prefetcher ayarinin q = -1 (sadece baslatma) calismasi cikarilarak TEK GATE'in
degerleri bulunur. Ortalama sureler agirlikli olarak cikarilir.

Kullanim:
  mkdir -p /tmp/g5 && tar xzf sim/gem5/runs/gem5_runs_n20.tar.gz -C /tmp/g5
  python3 round_c_arch_sim/gem5/ozet_cikar.py /tmp/g5/m5out round_c_arch_sim/results/gem5_n20_ozet.csv
"""
import os, re, sys, csv

m5out, out = sys.argv[1], sys.argv[2]
N = 20
PAIRS, LINES = 2 ** (N - 1), 2 ** N * 8 // 64
TUR1 = {("none", "none"), ("stride", "none"), ("none", "stride"), ("tagged", "stride")}
ORDER = {"none": 0, "stride": 1, "tagged": 2, "bop": 3, "spp": 4, "ampm": 5, "dcpt": 6}

def stats(d):
    p = os.path.join(m5out, d, "stats.txt")
    if not os.path.exists(p):
        return None
    txt = open(p).read().split("---------- End Simulation Statistics")[0]
    s = {}
    for line in txt.splitlines():
        m = re.match(r"^(\S+)\s+([-\d.eE+]+|nan|inf)\s", line)
        if m:
            try: s[m.group(1)] = float(m.group(2))
            except ValueError: pass
    return s

def g(s, k):
    return s.get(k, 0.0)

runs = {}
for d in os.listdir(m5out):
    m = re.match(rf"^n{N}_([a-z]+)_([a-z]+)_q(-?\d+)$", d)
    if m:
        runs[(m.group(1), m.group(2), int(m.group(3)))] = d

L1, L2 = "system.cpu.dcache", "system.l2cache"
rows = []
for (l1, l2, q), d in runs.items():
    if q < 0:
        continue
    s, b = stats(d), stats(runs.get((l1, l2, -1), ""))
    if not s or not b:
        continue
    dif = lambda k: g(s, k) - g(b, k)
    def avg(lat_k, cnt_k):          # yalnizca gate'e ait ortalama (ns); tick = 1 ps
        c = dif(cnt_k)
        return (g(s, lat_k) * g(s, cnt_k) - g(b, lat_k) * g(b, cnt_k)) / c / 1000 if c > 0 else float("nan")
    gate_ms = dif("simSeconds") * 1e3
    rows.append(dict(
        round=1 if (l1, l2) in TUR1 else 2, l1_prefetcher=l1, l2_prefetcher=l2, q=q, stride_bytes=(1 << q) * 8,
        gate_ms=gate_ms, ns_per_pair=gate_ms * 1e6 / PAIRS,
        l1d_demand_miss=dif(f"{L1}.demandMisses::total"),
        l1d_miss_waits_inflight=dif(f"{L1}.demandMshrHits::total"),
        l1d_miss_sent_to_l2=dif(f"{L1}.demandMshrMisses::total"),
        served_by_l2_hit=dif(f"{L2}.demandHits::cpu.data"),
        served_by_l2_inflight=dif(f"{L2}.demandMshrHits::cpu.data"),
        served_by_dram=dif(f"{L2}.demandMisses::cpu.data") - dif(f"{L2}.demandMshrHits::cpu.data"),
        l1d_avg_miss_latency_ns=avg(f"{L1}.demandAvgMissLatency::total", f"{L1}.demandMisses::total"),
        l2_avg_miss_latency_ns=avg(f"{L2}.demandAvgMissLatency::cpu.data", f"{L2}.demandMisses::cpu.data"),
        l2_miss_all_requestors=dif(f"{L2}.demandMisses::total"),
        lines_in_vector=LINES,
        l1_pf_issued=dif(f"{L1}.prefetcher.pfIssued"), l1_pf_useful=dif(f"{L1}.prefetcher.pfUseful"),
        l1_pf_late=dif(f"{L1}.prefetcher.pfLate"),
        l2_pf_issued=dif(f"{L2}.prefetcher.pfIssued"), l2_pf_useful=dif(f"{L2}.prefetcher.pfUseful"),
        l2_pf_late=dif(f"{L2}.prefetcher.pfLate"),
        dram_read_MB=dif("system.mem_ctrl.dram.bytesRead::total") / 1e6,
        dram_write_MB=dif("system.mem_ctrl.dram.bytesWritten::total") / 1e6,
        sim_cycles=dif("system.cpu.numCycles"), instructions=dif("simInsts")))

base = {(r["l1_prefetcher"], r["l2_prefetcher"]): r["ns_per_pair"] for r in rows if r["q"] == 0}
for r in rows:
    r["slowdown_vs_q0_pct"] = (r["ns_per_pair"] / base[(r["l1_prefetcher"], r["l2_prefetcher"])] - 1) * 100
rows.sort(key=lambda r: (r["round"], ORDER[r["l1_prefetcher"]], ORDER[r["l2_prefetcher"]], r["q"]))

cols = ["round", "l1_prefetcher", "l2_prefetcher", "q", "stride_bytes", "gate_ms", "ns_per_pair", "slowdown_vs_q0_pct",
        "l1d_demand_miss", "l1d_miss_waits_inflight", "l1d_miss_sent_to_l2", "served_by_l2_hit",
        "served_by_l2_inflight", "served_by_dram", "l1d_avg_miss_latency_ns", "l2_avg_miss_latency_ns",
        "l2_miss_all_requestors", "lines_in_vector", "l1_pf_issued", "l1_pf_useful", "l1_pf_late",
        "l2_pf_issued", "l2_pf_useful", "l2_pf_late", "dram_read_MB", "dram_write_MB", "sim_cycles", "instructions"]
def fmt(c, v):
    if isinstance(v, str): return v
    if c in ("gate_ms",): return f"{v:.3f}"
    if c in ("ns_per_pair", "dram_read_MB", "dram_write_MB"): return f"{v:.2f}"
    if c in ("slowdown_vs_q0_pct", "l1d_avg_miss_latency_ns", "l2_avg_miss_latency_ns"):
        return "" if v != v else f"{v:.1f}"
    return str(int(round(v)))
with open(out, "w", newline="") as f:
    w = csv.writer(f); w.writerow(cols)
    for r in rows: w.writerow([fmt(c, r[c]) for c in cols])
print(f"{len(rows)} satir -> {out}")
