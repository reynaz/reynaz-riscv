# Hoca toplantisi icin gem5 vs board figur + tablo. Mevcut sonuc dosyalarina dokunmaz.
import csv, os
import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt
R = os.path.join(os.path.dirname(os.path.abspath(__file__)), "../../round_c_arch_sim/results")
cmp_rows = list(csv.DictReader(open(f"{R}/karsilastirma_board_gem5.csv")))
oz = list(csv.DictReader(open(f"{R}/gem5_n20_ozet.csv")))
cfg_cols = [c for c in cmp_rows[0] if c.startswith("gem5_")]
def lab(c): return c.replace("gem5_r1_","").replace("gem5_r2_","").replace("_slowdown_pct","")
qs_b = [int(r["q"]) for r in cmp_rows if int(r["q"]) <= 11]
board = [float(r["board_slowdown_pct"]) for r in cmp_rows if int(r["q"]) <= 11]
g = {}
for c in cfg_cols:
    g[c] = [(int(r["q"]), float(r[c])) for r in cmp_rows if r[c] != ""]

hi = {"none+none": ("#8a8a8a", "gem5: prefetch yok (none+none)"),
      "none+stride": ("#f47230", "gem5: L2 stride (none+stride)"),
      "stride+none": ("#257de0", "gem5: L1 stride (stride+none)"),
      "stride+spp": ("#00b894", "gem5: L1 stride + L2 SPP")}
plt.rcParams.update({"font.size": 10, "axes.spines.top": False, "axes.spines.right": False})
fig, (a, b) = plt.subplots(1, 2, figsize=(12, 4.6), gridspec_kw={"width_ratios": [1.4, 1]})
for c in cfg_cols:
    L = lab(c)
    if L in hi: continue
    xs, ys = zip(*g[c]); a.plot(xs, ys, color="#c8c8c8", lw=1.2, marker="o", ms=3, zorder=1)
a.plot([], [], color="#c8c8c8", lw=1.2, label="gem5: diger 4 ayar (tagged+stride, stride+bop, stride+ampm, ampm+none)")
for c in cfg_cols:
    L = lab(c)
    if L not in hi: continue
    xs, ys = zip(*g[c]); col, name = hi[L]
    a.plot(xs, ys, color=col, lw=2, marker="o", ms=5, label=name, zorder=2)
a.plot(qs_b, board, color="#111111", lw=3, marker="s", ms=6, label="Board (OrangePi RV2 / X60, n=24)", zorder=3)
for q, v in zip(qs_b, board):
    if q in (7, 8): a.annotate(f"+{v:.0f}%", (q, v), textcoords="offset points", xytext=(10, -4), fontsize=10, fontweight="bold")
a.annotate("gem5 stride prefetcher\nq=4'te cokuyor (+66/+80%)\nboard: +1.3%", xy=(4, 75), xytext=(0.1, 45), fontsize=9, color="#444", arrowprops=dict(arrowstyle="->", color="#888"))
a.axhline(0, color="#999", lw=0.8)
a.set_xticks(range(0, 12)); a.set_xlabel("Hedef qubit q  (stride = 2^q x 8 B)")
a.set_ylabel("q=0'a gore yavaslama (%)")
a.set_title("(a) Yavaslama: board vs gem5 (8 prefetcher ayari, n=20)", loc="left", fontsize=11)
a.grid(axis="y", color="#eee"); a.legend(fontsize=8, frameon=False, loc="upper right")
a.set_ylim(-8, 135)

# (b) mekanizma: none+stride ayarinda L1D miss'ler nereden servis ediliyor
rows = [r for r in oz if r["l1_prefetcher"] == "none" and r["l2_prefetcher"] == "stride"]
qs = [int(r["q"]) for r in rows]
tot = [float(r["l1d_miss_sent_to_l2"]) for r in rows]
l2 = [max(0, float(r["served_by_l2_hit"]) + float(r["served_by_l2_inflight"])) for r in rows]
dr = [float(r["served_by_dram"]) for r in rows]
l2p = [100 * x / t for x, t in zip(l2, tot)]; drp = [100 * x / t for x, t in zip(dr, tot)]
b.bar(qs, l2p, color="#00b894", width=0.7, label="L2'den servis (ucuz)", edgecolor="white", lw=1)
b.bar(qs, drp, bottom=l2p, color="#f47230", width=0.7, label="DRAM'den servis (pahali)", edgecolor="white", lw=1)
sl = [float(r["slowdown_vs_q0_pct"]) for r in rows]
for q, s, p in zip(qs, sl, drp):
    b.text(q, 102, (f"{s:+.0f}%" if round(s) != 0 else "0%"), ha="center", fontsize=8, color="#222")
b.text(-0.6, 109, "yavaslama:", fontsize=8, color="#555")
b.set_ylim(0, 115); b.set_xticks(qs); b.set_xlabel("Hedef qubit q")
b.set_ylabel("L1D miss'lerin payi (%)")
b.set_title("(b) gem5 none+stride: miss SAYISI ayni (131k),\n    fark nereden servis edildiginde", loc="left", fontsize=11)
b.legend(fontsize=8, frameon=False, loc="lower right")
fig.text(0.01, 0.005, "Not: gem5 kalibre degil (L2 ~15 vs ~34 cycle, DRAM 66 vs ~172 ns, DDR4 vs LPDDR4X); bu yuzden mutlak sure degil q=0'a gore yavaslama karsilastiriliyor. Board n=24, gem5 n=20; stride ayni q'da ayni.", fontsize=7.5, color="#555")
fig.tight_layout(rect=(0, 0.03, 1, 1))
fig.savefig("gem5_vs_board_slowdown.png", dpi=200); fig.savefig("gem5_vs_board_slowdown.pdf")

# Tablo
out = []
for r in cmp_rows:
    q = int(r["q"])
    if q > 11: continue
    vals = {lab(c): r[c] for c in cfg_cols if r[c] != ""}
    nums = [float(v) for v in vals.values()]
    ns = next((x for x in rows if int(x["q"]) == q), None)
    out.append({"q": q, "stride_B": r["stride_bytes"], "board_slowdown_pct": r["board_slowdown_pct"],
        "board_lines_not_prefetched_pct": r["board_lines_not_prefetched_pct"],
        "gem5_min_pct": f"{min(nums):.1f}" if nums else "", "gem5_max_pct": f"{max(nums):.1f}" if nums else "",
        "gem5_max_config": max(vals, key=lambda k: float(vals[k])) if vals else "",
        "gem5_none+stride_pct": vals.get("none+stride", ""),
        "gem5_none+stride_dram_served_pct": f"{100*float(ns['served_by_dram'])/float(ns['l1d_miss_sent_to_l2']):.1f}" if ns else ""})
with open("gem5_vs_board_tablo.csv", "w", newline="") as f:
    w = csv.DictWriter(f, fieldnames=list(out[0])); w.writeheader(); w.writerows(out)
with open("gem5_vs_board_tablo.md", "w") as f:
    f.write("| q | stride | Board yavaslama | Board prefetch edilmeyen line % | gem5 min | gem5 max (ayar) | gem5 none+stride | none+stride DRAM'den servis % |\n|---|---|---|---|---|---|---|---|\n")
    for o in out:
        f.write(f"| {o['q']} | {o['stride_B']} B | {float(o['board_slowdown_pct']):+.1f}% | {o['board_lines_not_prefetched_pct']} | "
                + (f"{float(o['gem5_min_pct']):+.1f}% | {float(o['gem5_max_pct']):+.1f}% ({o['gem5_max_config']}) | {float(o['gem5_none+stride_pct']):+.1f}% | {o['gem5_none+stride_dram_served_pct']} |\n" if o['gem5_min_pct'] else "- | - | - | - |\n"))
print(open("gem5_vs_board_tablo.md").read())
