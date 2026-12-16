#!/bin/bash
# run_round_d.sh - Tur D: gercek DRAM -> CPU bant genisligi (SpacemiT ddraxi_mon, /dev/ddr_bw).
# Hoca 1'in istegi: gate_sweep'te hesaplanan "etkin" bant yerine RAM'den gercekten gelen bayt.
# KARTTA calistir:
#   cd ~/reynaz-riscv && bash round_d_dram_bw/scripts/run_round_d.sh
# Toplam ~5-8 dakika. Sonra Mac'te:
#   scp -r rDogan@<kart>:~/reynaz-riscv/round_d_dram_bw/results/<tarih> round_d_dram_bw/results/
#
# Adimlar:
#   0) Aygit kontrolu (/dev/ddr_bw), gerekirse okuma izni (sudo, bir kez, yeniden baslatinca geri doner)
#   1) Derleme
#   2) probe + idle: port/master tablosu, bos sistemin arka plan trafigi
#   3) calib: bilinen trafik (256 MiB x4 oku / yaz / oku-yaz) -> sayac dogru mu?
#   4) gate_sweep_ddr n=24 (128 MB) 1/2/4/8 thread  -> her q icin DRAM'den okunan bayt ve GB/s
#   5) gate_sweep_ddr n=20 (8 MB)  1/2/4/8 thread  -> son olcumlerin boyutu
#   6) STREAM 10M, 1 ve 4 thread, ddrbw_mon altinda (sağlama: STREAM'in GB/s'i ile sayac ayni mi)
set -e
cd ~/reynaz-riscv
R="bash ./common/run_exp.sh"
export RESULTS_DIR=~/reynaz-riscv/round_d_dram_bw/results
D=round_d_dram_bw/results/$(date +%F); mkdir -p bin "$D"
uptime
LOAD=$(cut -d' ' -f1 /proc/loadavg)
if awk "BEGIN{exit !($LOAD > 0.5)}"; then
  echo "UYARI: yuk $LOAD - baskasi calisiyor olabilir. Devam icin Enter, iptal icin Ctrl-C"; read
fi

echo "== 0) /dev/ddr_bw kontrolu"
set +e   # kesif adimi: eksik dosya olursa script durmasin
{
  echo "### kernel"; uname -a
  echo "### /dev ddr"; ls -l /dev | grep -i -E 'ddr|bw' || echo "(yok)"
  echo "### surucu"; ls -l /sys/bus/platform/devices/c0058500.ddraxi_mon/driver 2>&1
  echo "### dmesg ddrbw"; dmesg 2>/dev/null | grep -i -E 'ddrbw|ddraxi|ddr_bw' | head || echo "(dmesg okunamadi)"
  echo "### devfreq"; ls /sys/class/devfreq 2>&1; cat /sys/class/devfreq/*/cur_freq 2>/dev/null
} > "$D/ddrbw_kesif_$(date +%H%M%S).txt" 2>&1
set -e
if [ ! -e /dev/ddr_bw ]; then
  echo "DUR: /dev/ddr_bw yok. $D/ddrbw_kesif_*.txt dosyasini Claude'a gonder."; exit 1
fi
if [ ! -r /dev/ddr_bw ]; then
  echo "/dev/ddr_bw okunamiyor (sadece root). Okuma izni veriliyor (sudo sifre sorabilir; yeniden baslatinca eski haline doner):"
  sudo chmod a+r /dev/ddr_bw || { echo "DUR: sudo yok. Yoneticiden 'sudo chmod a+r /dev/ddr_bw' iste."; exit 1; }
fi
ls -l /dev/ddr_bw

echo "== 1) Derleme"
gcc -O2 round_d_dram_bw/src/ddrbw_mon.c -o bin/ddrbw_mon
gcc -O3 -march=rv64gcv -fopenmp round_d_dram_bw/src/gate_sweep_ddr.c -o bin/gate_sweep_ddr
gcc -O3 -march=rv64gcv -fopenmp -DSTREAM_ARRAY_SIZE=10000000 -DNTIMES=20 \
    round_0_characterization/src/stream.c -o bin/stream_10000000

echo "== 2) probe + idle"
$R probe ./bin/ddrbw_mon probe
$R idle  ./bin/ddrbw_mon idle 3
P=$(ls -t $D/probe_*.csv | head -1); cat "$P"
echo "   (idx 4 satirinin adi CPU olmali)"

echo "== 3) Kalibrasyon (beklenen ve olculen MB yan yana)"
OMP_NUM_THREADS=1 OMP_PLACES="{0}" $R calib ./bin/ddrbw_mon calib 256
C=$(ls -t $D/calib_*.csv | head -1)
grep -v '^#' "$C" | cut -d, -f1-5,11,12
echo "   calib_read: cpu_rd_MB ~ expect_rd_MB (~1074) olmali; calib_write: cpu_wr_MB ~1074"

echo "== 4) gate_sweep_ddr n=24 (128 MB), 1/2/4/8 thread"
for T in 1 2 4 8; do
  OMP_NUM_THREADS=$T $R gsddr_n24_${T}t ./bin/gate_sweep_ddr 24 3
done

echo "== 5) gate_sweep_ddr n=20 (8 MB), 1/2/4/8 thread"
for T in 1 2 4 8; do
  OMP_NUM_THREADS=$T $R gsddr_n20_${T}t ./bin/gate_sweep_ddr 20 20
done

echo "== 6) STREAM 10M sağlama (ddrbw_mon altinda)"
for T in 1 4; do
  OMP_NUM_THREADS=$T $R stream_ddr_${T}t ./bin/ddrbw_mon run ./bin/stream_10000000
done

echo "== Ozet: q = 0,5,7,8,9 (n=24)  [threads, q, time_ms, model_GBps, cpu_rd_GBps, cpu_wr_GBps, rd_ratio]"
for f in $(ls $D/gsddr_n24_*t_*.csv); do
  awk -F, 'NR>1 && ($3==0||$3==5||$3==7||$3==8||$3==9) {printf "  %st q=%-2s %8s ms  model %6s  rd %6s  wr %6s  oran %s\n",$2,$3,$6,$8,$9,$10,$15}' "$f"
done
echo "== bitti: $D"
ls "$D"
