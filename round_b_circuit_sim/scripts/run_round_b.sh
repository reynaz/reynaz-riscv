#!/bin/bash
# run_round_b.sh - Tur B: gercek devrelerde (QFT, Grover, rastgele) varyant karsilastirmasi.
# KARTTA calistir (once Mac'te devreleri uret ve karta kopyala: round_b_circuit_sim/circuits/):
#   cd ~/reynaz-riscv && ./round_b_circuit_sim/scripts/run_round_b.sh <asama>
# Asamalar (tahmini sure, kart bossa):
#   test  : derleme + dogruluk (n=4..12, butun varyantlar, AoS ve SoA)     ~1 dk
#   n20   : n=20, 1/2/4/8 thread spread + 2/4 close, 5 varyant              ~8 dk
#   n22   : n=22, 1/4 thread spread + 4 close, 5 varyant                    ~20 dk
#   n24   : n=24, 4 thread spread 5 varyant + 1 thread base/B13             ~40 dk
#   soa   : n=22, 4 thread spread, AoS vs SoA (base, B13)                   ~4 dk
#   hepsi : hepsi sirayla (~75 dk; tahmin blocking kazancini saymaz, ust sinir)
# Tahmin modeli: tam gecis kapisi n=24 1t 157 ms, 2-4t ~56 ms, 8t ~66 ms; n azaldikca 2^(n-24).
# Kapi sayisi (3 devre toplam): n20 1130, n22 1198, n24 1330. Her ayar REPS+1 = 3 kosu.
# Varyantlar: base | B13 (parca 2^13 = 64 KB) | B14 (128 KB) | R (remap) | B13R
# Sonuclar: round_b_circuit_sim/results/<tarih>/turB_<devre>_n<n>_<T>t_<bind>_<varyant>_<duzen>_<saat>.{csv,meta,log}
set -e
cd ~/reynaz-riscv
R="bash ./common/run_exp.sh"   # bash ile: kopyalarken calistirma izni kaybolsa da calisir
export RESULTS_DIR=~/reynaz-riscv/round_b_circuit_sim/results
REPS=${REPS:-2}           # olculen tekrar (+1 isinma)
CIRCS=${CIRCS:-"qft grover random"}
mkdir -p bin

derle() {
  gcc -O3 -march=rv64gcv -fopenmp round_b_circuit_sim/src/circsim.c -o bin/circsim_aos -lm
  gcc -O3 -march=rv64gcv -fopenmp -DSOA round_b_circuit_sim/src/circsim.c -o bin/circsim_soa -lm
}

varyant_ops() {
  case $1 in
    base) echo "";;  B13) echo "-B 13";;  B14) echo "-B 14";;
    R) echo "-R";;   B13R) echo "-B 13 -R";;
  esac
}

# olc <n> <thread> <bind: spread|close> <duzen: aos|soa> <varyantlar...>
olc() {
  local n=$1 T=$2 bind=$3 lay=$4; shift 4
  for c in $CIRCS; do
    [ -f round_b_circuit_sim/circuits/${c}_n$n.txt ] || { echo "YOK: round_b_circuit_sim/circuits/${c}_n$n.txt (Mac'te gen_circuits.py calistir, karta kopyala)"; exit 1; }
    for v in "$@"; do
      OMP_NUM_THREADS=$T OMP_PLACES=cores OMP_PROC_BIND=$bind \
        $R turB_${c}_n${n}_${T}t_${bind}_${v}_${lay} \
        ./bin/circsim_$lay round_b_circuit_sim/circuits/${c}_n$n.txt -r $REPS $(varyant_ops $v)
    done
  done
}

asama_test() {
  derle
  local fail=0 cnt=0
  for lay in aos soa; do for c in qft grover random; do for n in 4 6 8 10 12; do
    for o in "" "-B 3" "-B 5" "-R" "-B 4 -R"; do for T in 1 4; do
      out=$(OMP_NUM_THREADS=$T ./bin/circsim_$lay round_b_circuit_sim/circuits/${c}_n$n.txt -r 1 \
            -c round_b_circuit_sim/circuits/ref/${c}_n$n.ref $o 2>&1 >/dev/null | grep DOGRULUK || true)
      cnt=$((cnt+1))
      echo "$out" | grep -q TAMAM || { fail=$((fail+1)); echo "HATA: $lay $c n=$n '$o' T=$T: $out"; }
    done; done
  done; done; done
  echo "dogruluk: $cnt testten $fail hatali"
  [ $fail -eq 0 ] || { echo "DUR: hata var, Claude'a yaz"; exit 1; }
}

asama_n20() {
  for T in 1 2 4 8; do olc 20 $T spread aos base B13 B14 R B13R; done
  for T in 2 4;     do olc 20 $T close  aos base B13 B14 R B13R; done
}
asama_n22() {
  for T in 1 4; do olc 22 $T spread aos base B13 B14 R B13R; done
  olc 22 4 close aos base B13 B14 R B13R
}
asama_n24() {
  olc 24 4 spread aos base B13 B14 R B13R
  olc 24 1 spread aos base B13
}
asama_soa() {
  olc 22 4 spread soa base B13
  olc 22 4 spread aos base B13
}

uptime
case ${1:-} in
  test) asama_test;;
  n20)  derle; asama_n20;;
  n22)  derle; asama_n22;;
  n24)  derle; asama_n24;;
  soa)  derle; asama_soa;;
  hepsi) asama_test; asama_n20; asama_n22; asama_n24; asama_soa;;
  *) sed -n 2,16p "$0"; exit 1;;
esac
echo "bitti. Mac'te: scp -r <kart>:~/reynaz-riscv/round_b_circuit_sim/results/$(date +%F) round_b_circuit_sim/results/"
