#!/bin/bash
# Live demo (21 Dec). On the board: cd ~/reynaz-riscv && bash round_e_prefetcher/scripts/demo.sh
# bin/ must already be built by run_round_eb.sh.  REPS=3 bash ... repeats inside each process; N=3 = fresh processes per variant (best is kept).
cd ~/reynaz-riscv
C=round_b_circuit_sim/circuits
REPS=${REPS:-1}

echo
echo "=== Part 1: Which strides does the prefetcher hide?   (L2 ~ 19 ns, DRAM ~ 172 ns)"
echo
PMU_OFF=1 ./bin/pf_probe stride -m 256 -r 1 -c 0 2>/dev/null | awk -F, '
  NR>1 && $1=="stride" && ($2==64||$2==128||$2==256||$2==512||$2==1024||$2==1536||$2==2048||$2==3072||$2==4096||$2==8192||$2==16384) {
    s = ($2>=1024) ? sprintf("%g KB",$2/1024) : sprintf("%d B",$2)
    v = ($8<35) ? "hidden by prefetcher" : ($8<100 ? "partly hidden" : "NOT prefetched -> full DRAM cost")
    if (!h) { printf "  %-8s  %12s   %s\n", "stride", "ns per line", "verdict"; h=1 }
    printf "  %-8s  %12.1f   %s\n", s, $8, v }'

# Each variant runs in N fresh processes (default 3). A fresh process lands in one of two
# run modes (Grover base: 6.70 s or 7.22 s), so we keep the FASTEST run of each variant:
# that compares every variant in the same (fast) mode.
N=${N:-3}
run() {  # $1 = label (unused), rest = options; prints best total time in ms over N processes
  for i in $(seq $N); do
    OMP_NUM_THREADS=1 taskset -c 0 ./bin/circsim_touch $C/grover_n20.txt -r $REPS "${@:2}" 2>/dev/null \
      | tail -n +2 | cut -d, -f11
  done | sort -n | head -1
}
row() { printf "  %-40s %7.2f s   %s\n" "$1" $(awk "BEGIN{print $2/1000}") "$3"; }
pct() { awk "BEGIN{printf \"%+.1f%%\", ($1/$b-1)*100}"; }
echo
echo "=== Part 2: Grover circuit, 20 qubits, 1 thread on core 0   (best of $N runs each, ~1 min)"
echo
b=$(run base)
t=$(run touch -T 7,8)
k=$(run block -B 13)
printf "  %-40s %8s   %s\n" "variant" "time" "vs base"
row "base" $b "-"
row "pre-touch on q7,q8 (software read-ahead)" $t "$(pct $t)"
row "blocking (chunks of 2^13 amplitudes)" $k "$(pct $k)"
echo
