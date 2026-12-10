#!/usr/bin/env python3
"""summarize_round_b.py - Tur B sonuclarini tabloya doker.
Kullanim: python3 round_b_circuit_sim/tools/summarize_round_b.py round_b_circuit_sim/results/2026-12-09 [n ...]
Her (devre, n, thread, binding, duzen) icin varyantlarin medyan suresini ve
baseline'a gore hizlanmayi yazar; ayni klasore summary_round_b.csv kaydeder."""
import csv, glob, os, re, statistics as st, sys
from collections import defaultdict

d = sys.argv[1]
ns = set(sys.argv[2:])
pat = re.compile(r"turB_(\w+?)_n(\d+)_(\d+)t_(spread|close)_(\w+?)_(aos|soa)_\d+\.csv$")
data = defaultdict(dict)
for f in sorted(glob.glob(os.path.join(d, "turB_*.csv"))):
    m = pat.search(os.path.basename(f))
    if not m or os.path.basename(f) == "summary_round_b.csv":
        continue
    c, n, T, bind, v, lay = m.groups()
    if ns and n not in ns:
        continue
    r = list(csv.DictReader(open(f)))
    if not r:
        print("BOS:", f); continue
    t = [float(x["toplam_ms"]) for x in r]
    data[(c, int(n), int(T), bind, lay)][v] = (st.median(t), max(t) / min(t) - 1, int(r[0]["kapi"]), int(r[0]["tam_gecis"]))

V = ["base", "B13", "B14", "R", "B13R"]
out = open(os.path.join(d, "summary_round_b.csv"), "w")
out.write("devre,n,thread,binding,duzen,varyant,medyan_ms,ms_kapi,hizlanma_base,tekrar_farki_yuzde,tam_gecis\n")
for k in sorted(data):
    dd = data[k]; base = dd.get("base", (None,))[0]
    cells = []
    for v in V:
        if v not in dd: continue
        ms, sp, g, tg = dd[v]
        h = base / ms if base else float("nan")
        cells.append(f"{v}:{ms:.0f}ms {h:.2f}x")
        out.write(f"{k[0]},{k[1]},{k[2]},{k[3]},{k[4]},{v},{ms:.1f},{ms/g:.3f},{h:.3f},{sp*100:.1f},{tg}\n")
    print(f"{k[0]:7s} n={k[1]} {k[2]}t {k[3]:6s} {k[4]} | " + " | ".join(cells))
out.close()
print("kaydedildi:", os.path.join(d, "summary_round_b.csv"))
