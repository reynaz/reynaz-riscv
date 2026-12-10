#!/bin/bash
# run_round_a.sh - Tur A teshis olcumleri (23 Kasim hoca gorusmesi).
# KARTTA calistir:
#   cd ~/reynaz-riscv && ./round_a_diagnostics/scripts/run_round_a.sh
# Toplam ~6-8 dakika. Bittiginde Mac'te sonuclari cek (scp -r ... round_a_diagnostics/results/).
#
# Adimlar:
#   0) Derleme (gate_sweep v4 degismedi; yeni: lat_chase, pmu_tara, zicbop_test)
#   1) PMU kesfi: hangi PMU'lar var (DDR/memory controller?), device tree event
#      eslemesi, cache bilgileri, ISA satiri  -> pmu_kesif_<saat>.txt
#   2) pmu_tara: raw event kodlari 0x00..0xff, 4 is yukuyle parmak izi
#   3) lat_chase: L1/L2/RAM latency (page ve full mod)
#   4) lat_chase iki thread: ayni cluster (0,1) vs farkli cluster (0,4)
#   5) zicbop_test: yazilim prefetch etkisi
#   6) gate_sweep n=15, 1t, donanim sayaclari (L2'den gelen miss'in maliyeti)
#   6b) gate_sweep n=20, 1t, donanim sayaclari (QEMU/gem5 ile ayni boyut)
#   7) gate_sweep unbound 1/2/4 thread (hoca: binding yapmadan dene)
#   8) gate_sweep 6 thread 3+3 dengeli yerlesim
set -e
cd ~/reynaz-riscv
R="bash ./common/run_exp.sh"   # bash ile: kopyalarken calistirma izni kaybolsa da calisir
export RESULTS_DIR=~/reynaz-riscv/round_a_diagnostics/results
D=round_a_diagnostics/results/$(date +%F); mkdir -p bin "$D"
S=$(date +%H%M%S)

uptime
LOAD=$(cut -d' ' -f1 /proc/loadavg)
if awk "BEGIN{exit !($LOAD > 0.5)}"; then
  echo "UYARI: yuk $LOAD - baskasi calisiyor olabilir. Devam icin Enter, iptal icin Ctrl-C"; read
fi

echo "== 0) Derleme"
gcc -O3 -march=rv64gcv -fopenmp common/gate_sweep.c -o bin/gate_sweep
gcc -O2 -pthread round_a_diagnostics/src/lat_chase.c   -o bin/lat_chase
gcc -O2          round_a_diagnostics/src/pmu_tara.c    -o bin/pmu_tara
gcc -O2          round_a_diagnostics/src/zicbop_test.c -o bin/zicbop_test

echo "== 0b) Hiz kontrolu (q=0 ~157 ms olmali)"
T0=$(OMP_NUM_THREADS=1 OMP_PLACES="{0}" OMP_PROC_BIND=true ./bin/gate_sweep 24 1 2>/dev/null | awk -F, 'NR==2{print $4}')
echo "q=0: $T0 ms"
if awk "BEGIN{exit !($T0 > 200)}"; then echo "DUR: gate_sweep yavas, Claude'a yaz"; exit 1; fi

echo "== 1) PMU kesfi -> $D/pmu_kesif_$S.txt"
set +e   # kesif adimi: eksik dosya olursa script durmasin
{
  echo "### uname";            uname -a
  echo "### cpuinfo (ilk cekirdek)"; awk '/^$/{exit} {print}' /proc/cpuinfo
  echo "### perf_event_paranoid"; cat /proc/sys/kernel/perf_event_paranoid
  echo "### /sys/bus/event_source/devices"
  for d in /sys/bus/event_source/devices/*; do
    echo "--- $(basename "$d") (type=$(cat "$d/type" 2>/dev/null), cpumask=$(cat "$d/cpumask" 2>/dev/null))"
    for f in "$d"/format/* "$d"/events/*; do
      [ -f "$f" ] && echo "  ${f#$d/}: $(cat "$f" 2>/dev/null)"
    done
  done
  echo "### platform aygitlari (ddr/dmc/pmu/mem/ciu)"
  ls /sys/bus/platform/devices 2>/dev/null | grep -i -E 'ddr|dmc|pmu|mem|ciu|ccu' || echo "(yok)"
  echo "### device tree: pmu dugumleri"
  for n in $(find /proc/device-tree -maxdepth 3 -iname '*pmu*' 2>/dev/null); do
    echo "--- $n"
    for p in "$n"/*; do
      [ -f "$p" ] || continue
      echo "  $(basename "$p"):"
      od -An -tx4 --endian=big "$p" 2>/dev/null | head -40 | sed 's/^/    /'
    done
  done
  echo "### device tree: riscv,isa-extensions (cpu0)"
  tr '\0' ' ' < /proc/device-tree/cpus/cpu@0/riscv,isa-extensions 2>/dev/null; echo
  echo "### cache bilgileri"
  for c in 0 4; do
    for i in /sys/devices/system/cpu/cpu$c/cache/index*; do
      echo "cpu$c $(basename $i): L$(cat $i/level) $(cat $i/type) $(cat $i/size) ways=$(cat $i/ways_of_associativity 2>/dev/null) line=$(cat $i/coherency_line_size 2>/dev/null) sets=$(cat $i/number_of_sets 2>/dev/null) shared=$(cat $i/shared_cpu_list)"
    done
  done
  echo "### dmesg pmu (izin varsa)"
  dmesg 2>/dev/null | grep -i -E 'pmu|perf' | head -20 || echo "(dmesg okunamadi)"
} > "$D/pmu_kesif_$S.txt" 2>&1
grep -A3 'event_source' "$D/pmu_kesif_$S.txt" | head -20
set -e

echo "== 2) Raw PMU event taramasi (~1-2 dk)"
$R pmu_tara ./bin/pmu_tara 0x00 0xff

echo "== 3) Latency: page modu (4 KB .. 256 MB) ve full modu (4 KB .. 64 MB)"
$R lat_page_c0 ./bin/lat_chase -m page -s 4 -S 262144 -c 0
$R lat_full_c0 ./bin/lat_chase -m full -s 4 -S 65536  -c 0
$R lat_page_c4 ./bin/lat_chase -m page -s 128 -S 2048 -c 4

echo "== 4) Iki L2 testi: her thread kendi tamponu (128 KB .. 1 MB), ayni anda"
$R lat2_ayni_0_1   ./bin/lat_chase -m page -s 128 -S 1024 -c 0,1
$R lat2_farkli_0_4 ./bin/lat_chase -m page -s 128 -S 1024 -c 0,4

echo "== 5) zicbop (yazilim prefetch) testi"
$R zicbop ./bin/zicbop_test

echo "== 6) gate_sweep n=15, 1 thread, cekirdek 0, donanim sayaclari"
GS_HWCNT=1 OMP_NUM_THREADS=1 OMP_PLACES="{0}" $R v4_n15_hw_1t ./bin/gate_sweep 15 50

echo "== 6b) gate_sweep n=20, 1 thread, cekirdek 0, donanim sayaclari (QEMU ve gem5 ile ayni boyut)"
GS_HWCNT=1 OMP_NUM_THREADS=1 OMP_PLACES="{0}" $R v4_n20_hw_1t ./bin/gate_sweep 20 20

echo "== 7) gate_sweep binding YOK: 1, 2, 4 thread (n=24)"
for T in 1 2 4; do
  OMP_NUM_THREADS=$T OMP_PROC_BIND=false $R v4_unbound_${T}t ./bin/gate_sweep 24 5
done

echo "== 8) gate_sweep 6 thread, 3+3 dengeli (n=24)"
OMP_NUM_THREADS=6 OMP_PLACES="{0},{1},{2},{4},{5},{6}" OMP_PROC_BIND=true $R v4_6t_dengeli_3arti3 ./bin/gate_sweep 24 5

echo "== bitti: $D"
ls "$D" | tail -40
