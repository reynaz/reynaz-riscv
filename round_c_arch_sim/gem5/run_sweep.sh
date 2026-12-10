#!/bin/bash
# run_sweep.sh - gem5'te q taramasi: her prefetcher ayari x her q icin gs_sim'i
# calistirir; q=-1 (sadece baslatma) calismasini cikararak TEK gate uygulamasinin
# suresini, L1D/L2 miss'lerini, prefetch sayilarini ve DRAM trafigini yazar.
#
# Kullanim (AWS'te, aws_kurulum.sh'tan sonra):
#   cd ~/sim/gem5 && bash run_sweep.sh            # varsayilan: n=20, q=0,3..11
#   N=20 QS="5 6 7 8" PFS="none:none stride:none" bash run_sweep.sh
# Sure: MinorCPU yavas (~0.5-1 M komut/sn). n=20'de bir calisma ~1-2 dk;
# 3 ayar x 10 calisma, 8 vCPU'da ~10-20 dk.
# Cikti: results/gem5_n<N>.csv
set -e
cd "$(dirname "$0")"
GEM5=${GEM5:-$HOME/gem5/build/RISCV/gem5.opt}
N=${N:-20}
QS=${QS:-"0 3 4 5 6 7 8 9 10 11"}   # q=0: board ile kalibrasyon (18.9 ns/pair)
# prefetcher ayarlari: "l1pf:l2pf"
PFS=${PFS:-"none:none stride:none none:stride tagged:stride"}
JOBS=${JOBS:-$(nproc)}
CC=${CC:-$(command -v riscv64-linux-gnu-gcc-14 || command -v riscv64-linux-gnu-gcc)}
mkdir -p bin results m5out

# Varsayilan: klasordeki HAZIR bin/gs_sim (gcc 14.2 cross, -O3 -march=rv64gc -static).
# Boylece farkli makinelerde (AWS, OrbStack) birebir ayni binary calisir.
# Yeniden derlemek icin: REBUILD=1 bash run_sweep.sh
if [ "${REBUILD:-0}" = 1 ] && [ -n "$CC" ]; then
  $CC -O3 -march=rv64gc -static ../gs_sim.c -o bin/gs_sim
elif [ -f bin/gs_sim ]; then
  chmod +x bin/gs_sim
else
  echo "HATA: bin/gs_sim yok (REBUILD=1 ve bir riscv64 cross compiler gerekli)"; exit 1
fi
sha256sum bin/gs_sim | tee results/gs_sim_sha256.txt

jobs=()
for pf in $PFS; do
  for q in -1 $QS; do jobs+=("$pf $q"); done
done
printf '%s\n' "${jobs[@]}" | xargs -P "$JOBS" -L1 bash -c '
  pf=$0; q=$1; l1=${pf%%:*}; l2=${pf##*:}
  out=m5out/n'"$N"'_${l1}_${l2}_q$q
  [ -f $out/stats.txt ] && grep -q simSeconds $out/stats.txt && exit 0
  '"$GEM5"' -d $out x60_se.py --bin bin/gs_sim --args "'"$N"' $q" --l1pf $l1 --l2pf $l2 > $out.log 2>&1 \
    && echo "tamam: $pf q=$q" || echo "HATA: $pf q=$q (bkz $out.log)"'

python3 - "$N" "$PFS" "$QS" > results/gem5_n$N.csv <<'EOF'
import sys, re
N, PFS, QS = sys.argv[1], sys.argv[2].split(), sys.argv[3].split()
keys = {  # cikti sutunu: stats.txt'teki ad (gem5 surumune gore farkli olabilir)
  "sim_s":      [r"^simSeconds\s"],
  "cycles":     [r"^system\.cpu\.numCycles\s"],
  "insts":      [r"^simInsts\s"],
  "l1d_miss":   [r"^system\.cpu\.dcache\.demandMisses::total\s", r"^system\.cpu\.dcache\.overallMisses::total\s"],
  "l1d_pf_iss": [r"^system\.cpu\.dcache\.prefetcher\.pfIssued\s"],
  "l2_miss":    [r"^system\.l2cache\.demandMisses::total\s", r"^system\.l2cache\.overallMisses::total\s"],
  "l2_pf_iss":  [r"^system\.l2cache\.prefetcher\.pfIssued\s"],
  "dram_rd_B":  [r"^system\.mem_ctrl\.dram\.bytesRead::total\s", r"^system\.mem_ctrl\.bytesReadSys\s"],
  "dram_wr_B":  [r"^system\.mem_ctrl\.dram\.bytesWritten::total\s", r"^system\.mem_ctrl\.bytesWrittenSys\s"],
}
def read(path):
    try: txt = open(path).read()
    except OSError: return None
    txt = txt.split("---------- End Simulation Statistics")[0]
    d = {}
    for k, pats in keys.items():
        for pat in pats:
            m = re.search(pat + r"+([-\d.e+]+)", txt, re.M)
            if m: d[k] = float(m.group(1)); break
    return d
cols = list(keys)
print("n,l1pf,l2pf,q,stride_bytes," + ",".join(cols) + ",gate_ms,ns_per_pair")
pairs = 2 ** (int(N) - 1)
for pf in PFS:
    l1, l2 = pf.split(":")
    base = read(f"m5out/n{N}_{l1}_{l2}_q-1/stats.txt")
    for q in QS:
        r = read(f"m5out/n{N}_{l1}_{l2}_q{q}/stats.txt")
        if not r or not base: print(f"{N},{l1},{l2},{q},,eksik"); continue
        diff = {k: r.get(k, float("nan")) - base.get(k, float("nan")) for k in cols}
        ms = diff["sim_s"] * 1e3
        print(f"{N},{l1},{l2},{q},{(1<<int(q))*8}," + ",".join(f"{diff[k]:.6g}" for k in cols)
              + f",{ms:.3f},{ms*1e6/pairs:.2f}")
EOF
echo "kaydedildi: results/gem5_n$N.csv"
(column -s, -t results/gem5_n$N.csv 2>/dev/null || cat results/gem5_n$N.csv) | head -50
