#!/bin/bash
# run_round_eb.sh - Tur E->B: "kotu qubit'lerde sirali on okuma" (-T 7,8) gercek devrelerde
# + Tur E'nin eksik iki olcumu (k-qubit fusion, sayacsiz kontrol).
# KARTTA calistir:
#   cd ~/reynaz-riscv && bash round_e_prefetcher/scripts/run_round_eb.sh
# Sure ~12-14 dk (kart bossa). Sonra Mac'te:
#   scp -r rDogan@172.25.3.232:~/reynaz-riscv/round_e_prefetcher/results ~/reynaz-riscv/round_e_prefetcher/
#
# Adimlar:
#   1) derleme (circsim_touch: Tur B ile ayni bayraklar, -march=rv64gcv)
#   2) dogruluk: n=10/12 devreler, -T'li butun varyantlar referansa karsi
#   3) n=20 QFT / rastgele / Grover; 1, 4, 8 thread (spread);
#      varyant: base | T (on okuma 7,8) | R78 (remap, yavas=7,8) | B13 | B13T | B13R78
#   4) Tur E eksikleri: gate_pf k (fusion) ve pf_probe stride PMU_OFF=1
set -e
cd ~/reynaz-riscv
D=round_e_prefetcher/results/$(date +%F)_devre
mkdir -p bin "$D"
T0=$(date +%H%M%S)
REPS=${REPS:-3}
uptime
LOAD=$(cut -d' ' -f1 /proc/loadavg)
if awk "BEGIN{exit !($LOAD > 0.5)}"; then
  echo "UYARI: yuk $LOAD - baskasi calisiyor olabilir. Devam icin Enter, iptal icin Ctrl-C"; read
fi
{ uname -a; cat /proc/loadavg; cat /sys/devices/system/cpu/cpu0/cpufreq/scaling_governor /sys/devices/system/cpu/cpu0/cpufreq/scaling_cur_freq; } > "$D/sysinfo_$T0.txt" 2>&1

echo "== 1) derleme"
gcc -O3 -march=rv64gcv -fopenmp round_e_prefetcher/src/circsim_touch.c -o bin/circsim_touch -lm
gcc -O2 -march=rv64gc -fno-tree-vectorize round_e_prefetcher/src/pf_probe.c -o bin/pf_probe
gcc -O3 -march=rv64gc round_e_prefetcher/src/gate_pf.c -o bin/gate_pf -lm

echo "== 2) dogruluk"
C=round_b_circuit_sim/circuits
fail=0; cnt=0
for c in qft grover random; do for n in 10 12; do
  for o in "-T 0,1,2,3,4,5,6,7,8,9,10,11" "-B 4 -T 0,1,2,3" "-B 6 -T 2,5" "-B 5 -R -T 1,3,4"; do for T in 1 4; do
    out=$(OMP_NUM_THREADS=$T ./bin/circsim_touch $C/${c}_n$n.txt -r 1 -c $C/ref/${c}_n$n.ref $o 2>&1 >/dev/null | grep DOGRULUK || true)
    cnt=$((cnt+1))
    echo "$out" | grep -q TAMAM || { fail=$((fail+1)); echo "HATA: $c n=$n '$o' T=$T: $out"; }
  done; done
done; done
echo "dogruluk: $cnt testten $fail hatali" | tee "$D/dogruluk_$T0.txt"
[ $fail -eq 0 ] || { echo "DUR: dogruluk hatasi"; exit 1; }

ops() { case $1 in base) echo "";; T) echo "-T 7,8";; R78) echo "-R -S 7,8";; B13) echo "-B 13";; B13T) echo "-B 13 -T 7,8";; B13R78) echo "-B 13 -R -S 7,8";; esac; }

echo "== 3) n=20 devreler (~9-10 dk)"
for T in 1 4 8; do
  for c in qft random grover; do
    for v in base T R78 B13 B13T B13R78; do
      f="$D/eb_${c}_n20_${T}t_${v}_$T0.csv"
      OMP_NUM_THREADS=$T OMP_PLACES=cores OMP_PROC_BIND=spread \
        ./bin/circsim_touch $C/${c}_n20.txt -r $REPS $(ops $v) > "$f" 2> "${f%.csv}.log"
      med=$(tail -n +2 "$f" | cut -d, -f11 | sort -n | awk '{a[NR]=$1} END{print a[int((NR+1)/2)]}')
      echo "   $c ${T}t $v: medyan $med ms"
    done
  done
done

echo "== 4) Tur E eksikleri (~2-3 dk)"
./bin/gate_pf k 22 -r 3 -c 0 -b 13 > "$D/gate_pf_k_n22_$T0.csv"
PMU_OFF=1 ./bin/pf_probe stride -m 256 -r 3 -c 0 > "$D/pf_probe_stride_nopmu_$T0.csv"

echo "== ozet"
echo "devre,thread,varyant,medyan_ms" > "$D/ozet_$T0.csv"
for f in "$D"/eb_*_$T0.csv; do
  b=$(basename "$f" .csv); IFS=_ read -r _ c _ T v _ <<< "$b"
  med=$(tail -n +2 "$f" | cut -d, -f11 | sort -n | awk '{a[NR]=$1} END{print a[int((NR+1)/2)]}')
  echo "$c,${T%t},$v,$med" >> "$D/ozet_$T0.csv"
done
column -t -s, "$D/ozet_$T0.csv"
echo "== bitti: $D"
