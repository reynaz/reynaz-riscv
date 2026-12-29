#!/bin/bash
# run_benchmarks.sh - measurements for the paper. Run ON THE BOARD, from any directory:
#   bash run_benchmarks.sh test          build + correctness (including n=20)
#   bash run_benchmarks.sh stage1-pilot  qubit sweep, one run per configuration
#   bash run_benchmarks.sh alignment     does the array start address change the time of q7-q10?
#   bash run_benchmarks.sh stage1        qubit sweep, 10 separate runs per configuration, shuffled
#   bash run_benchmarks.sh stage2-pilot  prefetcher tests, one run per test
#   bash run_benchmarks.sh stage2        prefetcher tests, 10 separate runs per test, shuffled
#   bash run_benchmarks.sh stage2b-pilot block period, prefetch instructions, multi-qubit gates
#   bash run_benchmarks.sh stage2b       the same tests, 10 separate runs per test, shuffled
#   bash run_benchmarks.sh stage2c-pilot why q7 and q8 are slow: block order, period, position
#   bash run_benchmarks.sh stage2c       the same tests, 10 separate runs per test, shuffled
#   bash run_benchmarks.sh dram-pilot    DRAM counter check + one run per configuration
#   bash run_benchmarks.sh dram          DRAM traffic, 10 separate runs (needs access to /dev/ddr_bw)
# Output: results_<mode>_<date>.tgz
# Environment: ROUNDS, THREADS, SIZES, KERNELS, MAX_OTHER_LOAD
# Nothing is measured until the board is idle. A run disturbed by other processes is discarded
# and repeated.
set -u
cd "$(dirname "$0")" || exit 1

MODE=${1:-}
case $MODE in
  test) ;;
  stage1-pilot | stage2-pilot | stage2b-pilot | stage2c-pilot | dram-pilot) ROUNDS=1 ;;
  stage1 | stage2 | stage2b | stage2c | dram) ROUNDS=${ROUNDS:-10} ;;
  alignment) ROUNDS=${ROUNDS:-4} ;;
  *)
    sed -n 2,19p "$0"
    exit 1
    ;;
esac

MAX_OTHER_LOAD=${MAX_OTHER_LOAD:-10} # allowed load of other processes, % of one core (+2 per thread)
DEVICE=/dev/ddr_bw
CFLAGS="-O3 -Wall -Wno-unused-function -fopenmp -fno-tree-vectorize"
if [ "$(uname -m)" = riscv64 ]; then
  KERNELS=${KERNELS:-"scalar rvv"}
  TARGET_FLAGS="-march=rv64gcv"
else
  KERNELS=scalar
  TARGET_FLAGS=-DFAKE_DDR
  echo "(off-board test: no RVV, the DRAM counter is simulated)"
fi

mkdir -p bin
for program in test_kernels circuit_sim qubit_sweep prefetch_probe block_probe; do
  # shellcheck disable=SC2086  # the flags are meant to be split
  gcc $CFLAGS $TARGET_FLAGS "src/$program.c" -o "bin/$program" -lm || exit 1
done
gcc -O3 $TARGET_FLAGS -fopenmp src/dram_bench.c -o bin/dram_bench || exit 1

OUT_DIR=results_${MODE}_$(date +%F_%H%M%S)
LOG=$OUT_DIR/run.log
mkdir -p "$OUT_DIR"

log() { echo "$*" | tee -a "$LOG"; }

finish() {
  tar czf "$OUT_DIR.tgz" "$OUT_DIR"
  log "== Done: $(pwd)/$OUT_DIR.tgz"
}

{
  uname -a
  gcc --version | head -1
  echo "flags: $CFLAGS $TARGET_FLAGS"
  md5sum src/* run_benchmarks.sh
  grep -H . /sys/devices/system/cpu/cpu*/cpufreq/scaling_governor \
    /sys/kernel/mm/transparent_hugepage/enabled
  cat /proc/sys/kernel/perf_event_paranoid
  ls -l $DEVICE
} > "$OUT_DIR/system.txt" 2>&1

# ---------------- correctness ----------------
if [ "$MODE" = test ]; then
  failures=0
  total=0
  bin/test_kernels | tee -a "$LOG"
  [ "${PIPESTATUS[0]}" -eq 0 ] || failures=1

  check() { # check <threads> <circuit_sim arguments...>
    local threads=$1
    shift
    total=$((total + 1))
    if ! OMP_NUM_THREADS=$threads bin/circuit_sim "$@" > /dev/null 2>> "$LOG"; then
      failures=$((failures + 1))
      log "FAILED: threads=$threads $*"
    fi
  }

  REF_DIR=$(mktemp -d) || exit 1 # the n=20 fp64 references are computed once, on the board
  trap 'rm -rf "$REF_DIR"' EXIT
  for c in qft grover random; do
    # the fp64 reference code itself is checked against Qiskit
    check 8 -k scalar -r 0 -c -q "circuits/ref/${c}_n12.ref" "circuits/${c}_n12.txt"
    check 8 -k scalar -r 0 -w "$REF_DIR/$c.ref" "circuits/${c}_n20.txt"
  done
  for c in qft grover random; do
    for kernel in $KERNELS; do
      for threads in 1 4 8; do
        for options in "" "-B 13" "-B 13 -O"; do
          [ -z "$options" ] ||
            check $threads -k "$kernel" -B 5 -r 0 -q "circuits/ref/${c}_n12.ref" "circuits/${c}_n12.txt"
          # shellcheck disable=SC2086
          check $threads -k "$kernel" $options -r 0 -q "$REF_DIR/$c.ref" "circuits/${c}_n20.txt"
        done
      done
    done
  done
  if [ $failures -eq 0 ]; then
    log "CORRECTNESS OK ($total circuit tests)"
  else
    log "CORRECTNESS FAILED ($failures failures): do not start measuring"
  fi
  finish
  exit $((failures > 0))
fi

# ---------------- measurement infrastructure ----------------
board_load() { # load of the whole board over 2 s, % of one core
  local before after
  before=$(awk '/^cpu /{print $2+$3+$4+$7+$8+$9}' /proc/stat)
  sleep 2
  after=$(awk '/^cpu /{print $2+$3+$4+$7+$8+$9}' /proc/stat)
  awk -v d=$((after - before)) -v hz="$(getconf CLK_TCK)" 'BEGIN{printf "%.0f", 100*d/hz/2}'
}

wait_until_idle() {
  local load
  for _ in $(seq 1 60); do
    load=$(board_load)
    [ "$load" -le "$MAX_OTHER_LOAD" ] && return 0
    log "  board busy ($load%), waiting..."
    sleep 8
  done
  log "STOP: the board has been busy for 10 minutes, try again later."
  return 1
}

board_state() {
  local freq temp
  freq=$(cat /sys/devices/system/cpu/cpu[0-7]/cpufreq/scaling_cur_freq 2> /dev/null | sort -u | tr '\n' ' ')
  temp=$(cat /sys/class/thermal/thermal_zone*/temp 2> /dev/null | tr '\n' ' ')
  echo "$1,$(date +%T),load=$(cut -d' ' -f1-3 /proc/loadavg),freq=$freq,temp=$temp,users=$(who | wc -l)"
}

run_once() { # run_once <name> <threads> <command...>
  local name=$1 threads=$2 attempt other status
  shift 2
  for attempt in 1 2 3; do
    wait_until_idle || return 1
    board_state "$name before" >> "$OUT_DIR/board_state.csv"
    OMP_NUM_THREADS=$threads OMP_PLACES=cores OMP_PROC_BIND=spread \
      "$@" > "$OUT_DIR/$name.csv" 2> "$OUT_DIR/$name.err"
    status=$?
    board_state "$name after" >> "$OUT_DIR/board_state.csv"
    if [ $status -ne 0 ]; then
      log "ERROR ($name): $(cat "$OUT_DIR/$name.err")"
      return 1
    fi
    [ -s "$OUT_DIR/$name.err" ] && log "  $(sort -u "$OUT_DIR/$name.err")"
    other=$(awk -F, '/other_cpu_percent/{print $2}' "$OUT_DIR/$name.csv")
    if awk "BEGIN{exit !($other <= $MAX_OTHER_LOAD + 2*$threads)}"; then
      log "  ok $name (other processes $other%)"
      return 0
    fi
    mv "$OUT_DIR/$name.csv" "$OUT_DIR/$name.discarded$attempt"
    log "  $name discarded: other processes $other%, attempt $attempt/3"
  done
  log "  WARNING: no clean run of $name in 3 attempts, skipped"
  return 0
}

# ---------------- DRAM counter check ----------------
if [[ $MODE == dram* ]]; then
  if [ "$TARGET_FLAGS" != -DFAKE_DDR ]; then
    [ -e $DEVICE ] || { log "STOP: $DEVICE does not exist."; exit 1; }
    [ -r $DEVICE ] || { log "STOP: $DEVICE is not readable. An administrator must run: sudo chown $(id -un) $DEVICE"; exit 1; }
  fi
  log "== Counter check"
  run_once calib 1 bin/dram_bench calib 256 || exit 1
  [ -f "$OUT_DIR/calib.csv" ] || { log "STOP: no clean counter check."; exit 1; }
  awk -F, '$1!="test" && $1!="idle" && !/^#/ {
    printf "  %-10s read/expected %.2f, written/expected %.2f\n", $1, $4/$3, $5/$3 }' "$OUT_DIR/calib.csv" | tee -a "$LOG"
  if awk -F, '$1=="read"{r=$4/$3} $1=="write"{w=$5/$3} $1=="read_write"{a=$4/$3; b=$5/$3}
    END{exit !(r>0.9&&r<1.15&&w>0.9&&w<1.15&&a>0.9&&a<1.15&&b>0.9&&b<1.15)}' "$OUT_DIR/calib.csv"; then
    log "COUNTER OK"
  else
    log "COUNTER MISMATCH: do not start the main measurement before this is understood."
    [ "$MODE" = dram ] && { finish; exit 1; }
  fi
fi

# ---------------- multi-qubit gate check ----------------
if [[ $MODE == stage2b* ]]; then
  bin/test_kernels | tee -a "$LOG"
  [ "${PIPESTATUS[0]}" -eq 0 ] || { log "STOP: the kernels are wrong."; finish; exit 1; }
fi

# ---------------- rounds ----------------
ALIGNMENT_OFFSETS="0 4096 8192 12288 64 4160 2048"

# Raw X60 events (SpacemiT names). Odd rounds: b8 l2_load_access, b9 l2_load_miss.
# Even rounds: ae / af l1d_prefetch refill / hit.
events_option() { # events_option <round>
  [ "$TARGET_FLAGS" = -DFAKE_DDR ] && return
  if [ $(($1 % 2)) -eq 1 ]; then echo "-e cycles,instr,0xb8,0xb9"; else echo "-e cycles,instr,0xae,0xaf"; fi
}

list_runs() { # list_runs <round>: one "<name> <threads> <command...>" per line
  local round=$1 events kernel threads n offset
  events=$(events_option "$round")
  case $MODE in
    alignment)
      for kernel in $KERNELS; do for offset in $ALIGNMENT_OFFSETS; do
        echo "align_${kernel}_o${offset}_round$round 1 bin/qubit_sweep -k $kernel -n 22 -r 5 -s $round -Q 7,8,9,10,12 -o $offset $events"
      done; done
      ;;
    stage1*) # two start offsets, because q9 depends on them
      for kernel in $KERNELS; do for threads in ${THREADS:-1 4 8}; do for n in ${SIZES:-24 15}; do for offset in 0 4096; do
        echo "sweep_${kernel}_n${n}_${threads}t_o${offset}_round$round $threads bin/qubit_sweep -k $kernel -n $n -r 5 -s $round -o $offset $events"
      done; done; done; done
      ;;
    stage2b*)
      for test in period prefetch_op gates; do
        echo "probe_${test}_round$round 1 bin/prefetch_probe -t $test -s $round $events"
      done
      ;;
    stage2c*)
      for test in order period streams offset position gate; do
        echo "probe_block_${test}_round$round 1 bin/block_probe -t $test -s $round $events"
      done
      ;;
    stage2*)
      for test in stride runs streams lookahead load_sites swpf; do
        echo "probe_${test}_round$round 1 bin/prefetch_probe -t $test -s $round $events"
      done
      ;;
    dram*)
      for threads in ${THREADS:-1 2 4 8}; do
        echo "triad_${threads}t_round$round $threads bin/dram_bench triad 128 10"
        for kernel in $KERNELS; do
          echo "dram_${kernel}_n24_${threads}t_round$round $threads bin/qubit_sweep -k $kernel -n 24 -r 3 -s $round -D"
          echo "dram_${kernel}_n20_${threads}t_round$round $threads bin/qubit_sweep -k $kernel -n 20 -r 20 -s $round -D"
        done
      done
      ;;
  esac
}

log "== Measurement: $ROUNDS rounds"
for round in $(seq 1 "$ROUNDS"); do
  log "-- round $round/$ROUNDS ($(date +%T))"
  list_runs "$round" | sort -R > "$OUT_DIR/order_$round.txt"
  while read -r -a run <&3; do
    run_once "${run[@]}" || { finish; exit 1; }
  done 3< "$OUT_DIR/order_$round.txt"
done

# ---------------- summary ----------------
if [ "$MODE" = alignment ]; then
  log "== Summary (ns/pair; each number is a separate run)"
  for kernel in $KERNELS; do for offset in $ALIGNMENT_OFFSETS; do
    printf '  %-6s offset %5d:' "$kernel" "$offset"
    for q in 7 8 9 10 12; do
      awk -F, -v k="$kernel" -v o="$offset" -v q=$q '
        $1==k && $11==o && $4==q { s = s sprintf(" %5.1f", $8) }
        END { printf "  q%d%s", q, s }' "$OUT_DIR"/align_*.csv
    done
    echo
  done; done | tee -a "$LOG"
elif [[ $MODE == stage2b* ]]; then
  log "== Summary (first round): multi-qubit gates, ns/line at start offset 0 and 4096"
  awk -F, '
    $1=="gates" { t[$14,$7]=$17; targets[$14] }
    END { for (g in targets) printf "  %-9s %6.1f %6.1f\n", g, t[g,0], t[g,4096] }
  ' "$OUT_DIR/probe_gates_round1.csv" | sort -V | tee -a "$LOG"
elif [[ $MODE == stage2c* ]]; then
  log "== Summary (first round): window 1 MiB, ns/line by distance between consecutive blocks"
  awk -F, '
    $5==1048576 { name=$1 " " $10 " q" log($2/8)/log(2); t[name,$4]=$13; names[name] }
    END {
      for (n in names) {
        printf "  %-15s", n
        for (h=1024; h<=32768; h*=2) if ((n,h) in t) printf " %d:%.1f", h, t[n,h]
        print ""
      }
    }' "$OUT_DIR"/probe_block_{order,gate}_round1.csv | sort | tee -a "$LOG"
elif [[ $MODE == stage2* ]]; then
  # Two interleaved 1 KiB runs: which start offset and distance are slow? Full results: probe_*.csv
  log "== Summary (first round): streams, run 1 KiB, ns/line; distance 0 = one stream"
  awk -F, '
    $1=="streams" && $4==1024 { t[$7,$6]=$17; offsets[$7]; if ($6+0>max) max=$6+0 }
    END {
      for (o=0; o<8192; o+=2048) if (o in offsets) {
        printf "  offset %5d:", o
        for (d=0; d<=max; d+=1024) if ((o,d) in t) printf " %d:%.0f", d, t[o,d]
        print ""
      }
    }' "$OUT_DIR/probe_streams_round1.csv" | tee -a "$LOG"
else
  log "== Summary (first round, ns/pair)"
  for f in "$OUT_DIR"/{sweep,dram}_*_round1.csv; do
    [ -f "$f" ] && awk -F, '
      /^(scalar|rvv),/ { t[$4]=$8; label=$1" n="$2" "$3"t +"$11; if ($4>=12) { s+=$8; c++ } }
      END {
        printf "  %-22s", label
        for (q=0; q<=12; q++) if (q in t) printf " q%d:%.1f", q, t[q]
        if (c && (7 in t)) printf "  | q12+ mean %.1f, q7 slowdown %.0f%%", s/c, 100*(t[7]/(s/c)-1)
        print ""
      }' "$f"
  done | tee -a "$LOG"
fi
finish
