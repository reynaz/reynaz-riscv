#!/bin/bash
# aws_kurulum.sh - Ubuntu 22.04 / 24.04 (AWS x86 veya Mac'te OrbStack arm64) uzerinde gem5 + RISC-V cross
# compiler kurulumu. Tek seferlik.
#
# Onerilen instance: 8-16 vCPU, en az 32 GB RAM, 50 GB disk (ornek: m6i.2xlarge
# veya c6i.4xlarge). gem5 derlemesi paralel islerde is basina 1-2 GB RAM yiyor;
# RAM azsa derleme "killed" ile durur -> JOBS'u dusur.
#
# Kullanim (AWS'te):  bash aws_kurulum.sh
# Sure: paketler ~5 dk, gem5 derlemesi 8 vCPU'da ~45-90 dk (tmux icinde calistir!)
set -e
JOBS=${JOBS:-$(nproc)}

# Az RAM'li makinelerde (ör. 8 GB) derleme bellek yetmezliginden olmesin diye swap ekle
MEM_GB=$(awk '/MemTotal/{print int($2/1024/1024)}' /proc/meminfo)
if [ "$MEM_GB" -lt 16 ] && ! swapon --show | grep -q /swapfile; then
  echo "== RAM ${MEM_GB} GB: 8 GB swap ekleniyor"
  # OrbStack gibi container tabanli makinelerde swapon izinli olmayabilir: hata olursa devam et
  { sudo fallocate -l 8G /swapfile && sudo chmod 600 /swapfile && \
    sudo mkswap /swapfile && sudo swapon /swapfile; } || \
    echo "UYARI: swap eklenemedi; 'Killed' gorursen JOBS'u dusur (or. JOBS=3)"
fi
free -h

echo "== 1) Paketler"
sudo apt-get update
sudo DEBIAN_FRONTEND=noninteractive apt-get install -y \
  build-essential git m4 scons zlib1g zlib1g-dev libprotobuf-dev protobuf-compiler \
  libprotoc-dev libgoogle-perftools-dev python3-dev python3-pip libboost-all-dev \
  pkg-config libhdf5-serial-dev libpng-dev libelf-dev tmux
# RISC-V cross compiler (istege bagli; yoksa sim/gem5/bin/gs_sim hazir binary kullanilir)
sudo DEBIAN_FRONTEND=noninteractive apt-get install -y gcc-riscv64-linux-gnu || \
  echo "gcc-riscv64-linux-gnu kurulamadi; hazir binary kullanilacak"
# gcc 14 (board'daki gcc 14.2 ile ayni ana surum) varsa onu da kur
sudo DEBIAN_FRONTEND=noninteractive apt-get install -y gcc-14-riscv64-linux-gnu || \
  echo "gcc-14-riscv64-linux-gnu yok; riscv64-linux-gnu-gcc kullanilacak"

echo "== 2) gem5 kaynak"
# Iki makinede AYNI surum icin: ilk kurulumda stable dal alinir ve commit
# ~/gem5_surum.txt'ye yazilir. Ikinci makinede GEM5_COMMIT=<o commit> ile ayni surum alinir:
#   GEM5_COMMIT=abc123... JOBS=6 bash aws_kurulum.sh
cd ~
if [ ! -d gem5 ]; then
  if [ -n "$GEM5_COMMIT" ]; then
    mkdir gem5 && cd gem5 && git init -q
    git remote add origin https://github.com/gem5/gem5.git
    git fetch --depth 1 origin "$GEM5_COMMIT" && git checkout -q FETCH_HEAD
    cd ~
  else
    git clone --depth 1 --branch stable https://github.com/gem5/gem5.git
  fi
fi
cd gem5
git log -1 --format='gem5 commit: %H %cd' | tee ~/gem5_surum.txt

echo "== 3) gem5 derleme (RISCV, gem5.opt) - JOBS=$JOBS"
# gem5 ilk calistirmada git hook'larini kurmak icin Enter bekliyor; derlemeyi etkilemez,
# soruyu otomatik gecmek icin bos satir veriyoruz
echo | scons build/RISCV/gem5.opt -j"$JOBS"
ls -la build/RISCV/gem5.opt
echo "== bitti. Sonraki adim: cd ~/sim/gem5 && bash run_sweep.sh"
