#!/bin/bash
# run_round_e.sh - Tur E: X60 prefetcher tipi + blocking/q=7-8 + (varsa) prefetcher kapali kosu.
# KARTTA calistir:
#   cd ~/reynaz-riscv && bash round_e_prefetcher/scripts/run_round_e.sh
# Sure: ~5-8 dk (prefetcher kapatma modulu yuklu ise ~2 katı). Sonra Mac'te:
#   scp -r rDogan@172.25.3.232:~/reynaz-riscv/round_e_prefetcher/results/<tarih> round_e_prefetcher/results/
#
# Adimlar:
#   0) yuk kontrolu + sistem bilgisi (THP, cpuidle, /proc/x60_pf var mi)
#   1) derleme (pf_probe skaler/vektorsuz, gate_pf)
#   2) gate_pf check: blocking/prefetch varyantlari base ile ayni sonucu veriyor mu
#   3) pf_probe all (4 KB sayfa)  -> prefetcher tipi parmak izi + L1D miss/satir
#   4) pf_probe stride+chunks THP ile -> sayfa siniri etkisi buyuk sayfada kalkiyor mu
#   5) pf_probe stride PMU_OFF=1  -> sayaclar olcumu bozuyor mu (sure ayni olmali)
#   6) gate_pf q 22 -> q=0..12 base / blocking / blocking+touch / yazilim prefetch, G=1 ve G=4
#   7) gate_pf k 22 -> birlestirilmis k-qubit kapi (2^k akis)
#   8) /proc/x60_pf yazilabiliyorsa: prefetcher KAPALI iken 3 ve 6 tekrar, sonra tekrar AC
set -e
cd ~/reynaz-riscv
D=round_e_prefetcher/results/$(date +%F); mkdir -p bin "$D"
T=$(date +%H%M%S)
CORE=${CORE:-0}
N=${N:-22}
uptime
LOAD=$(cut -d' ' -f1 /proc/loadavg)
if awk "BEGIN{exit !($LOAD > 0.5)}"; then
  echo "UYARI: yuk $LOAD - baskasi calisiyor olabilir. Devam icin Enter, iptal icin Ctrl-C"; read
fi

echo "== 0) sistem bilgisi"
set +e
{
  echo "### uname"; uname -a
  echo "### loadavg"; cat /proc/loadavg
  echo "### THP"; cat /sys/kernel/mm/transparent_hugepage/enabled /sys/kernel/mm/transparent_hugepage/defrag
  echo "### governor/freq cpu$CORE"; cat /sys/devices/system/cpu/cpu$CORE/cpufreq/scaling_governor /sys/devices/system/cpu/cpu$CORE/cpufreq/scaling_cur_freq
  echo "### perf_event_paranoid"; cat /proc/sys/kernel/perf_event_paranoid
  echo "### cpuidle cpu$CORE"; for s in /sys/devices/system/cpu/cpu$CORE/cpuidle/state*; do echo "$s $(cat $s/name) disable=$(cat $s/disable) usage=$(cat $s/usage)"; done
  echo "### /proc/x60_pf"; cat /proc/x60_pf 2>&1
  echo "### firmware izleri"; dmesg 2>/dev/null | grep -i -E "opensbi|sbi specification|sbi implementation|x60pf" | head
  echo "### lsblk"; lsblk 2>&1 | head -30
} > "$D/sysinfo_$T.txt" 2>&1
set -e

echo "== 1) derleme"
gcc -O2 -march=rv64gc -fno-tree-vectorize -Wall round_e_prefetcher/src/pf_probe.c -o bin/pf_probe
gcc -O3 -march=rv64gc -Wall round_e_prefetcher/src/gate_pf.c -o bin/gate_pf -lm

echo "== 2) dogruluk kontrolu"
PMU_OFF=1 ./bin/gate_pf check 16 -b 12 | tee "$D/gate_pf_check_$T.txt" | tail -1
grep -q "check OK" "$D/gate_pf_check_$T.txt" || { echo "DUR: gate_pf dogruluk hatasi"; exit 1; }

run_all() {   # $1 = etiket (pfon / pfoff)
  L=$1
  echo "== 3) pf_probe all [$L] (~1-3 dk)"
  ./bin/pf_probe all -m 256 -r 3 -c $CORE > "$D/pf_probe_${L}_$T.csv"
  echo "== 6) gate_pf q n=$N [$L] (~1-2 dk)"
  ./bin/gate_pf q $N -r 3 -c $CORE -b 13 > "$D/gate_pf_q_n${N}_${L}_$T.csv"
}

run_all pfon

echo "== 4) THP ile stride + chunks"
./bin/pf_probe stride -m 256 -r 3 -c $CORE -H > "$D/pf_probe_stride_thp_$T.csv"
./bin/pf_probe chunks -m 256 -r 3 -c $CORE -H > "$D/pf_probe_chunks_thp_$T.csv"
grep -i -E "AnonHugePages" /proc/meminfo >> "$D/sysinfo_$T.txt"

echo "== 5) sayacsiz kontrol (stride)"
PMU_OFF=1 ./bin/pf_probe stride -m 256 -r 3 -c $CORE > "$D/pf_probe_stride_nopmu_$T.csv"

echo "== 7) gate_pf k n=$N (~1-2 dk)"
./bin/gate_pf k $N -r 3 -c $CORE -b 13 > "$D/gate_pf_k_n${N}_$T.csv"

echo "== 8) prefetcher kapali kosu"
if [ -w /proc/x60_pf ]; then
  trap 'echo 1 > /proc/x60_pf; cat /proc/x60_pf' EXIT     # ne olursa olsun tekrar AC
  echo 0 > /proc/x60_pf; cat /proc/x60_pf | tee -a "$D/sysinfo_$T.txt"
  run_all pfoff
  cat /proc/x60_pf | tee "$D/x60pf_after_pfoff_$T.txt"   # olcum sonunda hala KAPALI mi?
  echo 1 > /proc/x60_pf; trap - EXIT
  cat /proc/x60_pf
else
  echo "   /proc/x60_pf yok ya da yazilamiyor -> atlandi (bkz. firmware/README.md)"
fi

echo "== bitti: $D"
ls -l "$D"
