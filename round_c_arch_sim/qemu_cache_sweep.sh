#!/bin/bash
# qemu_cache_sweep.sh - gate_sweep kernel'ini (sim/gs_sim.c) QEMU user-mode + cache
# plugin altinda her q icin calistirir; X60'a benzeyen cache modelinde (prefetcher
# YOK) L1 ve L2 miss sayilarini cikarir. Binary instrumentation ornegi.
#
# Model: L1D 32 KB 4-way 64 B, L1I 32 KB 4-way, L2 512 KB 16-way 64 B, LRU.
# Gereken: QEMU (>= 8, --enable-plugins ile derlenmis), libcache.so, riscv64 cross gcc.
#
# Kullanim: QEMU=/yol/qemu-riscv64 PLUGIN=/yol/libcache.so ./sim/qemu_cache_sweep.sh <n> [paralel]
# Cikti:    round_c_arch_sim/results/qemu_cache_n<n>.csv
#   n,q,stride_bytes,pairs,data_acc,data_miss,l2_acc,l2_miss,insn
#   (hepsi q=-1 baslatma calismasi cikarilmis halde = TEK gate uygulamasi)
set -e
n=${1:-24}; PAR=${2:-2}
QEMU=${QEMU:-qemu-riscv64}; PLUGIN=${PLUGIN:-libcache.so}
CC=${CC:-riscv64-linux-gnu-gcc-14}
cd "$(dirname "$0")"
mkdir -p results bin logs
$CC -O3 -march=rv64gcv -static gs_sim.c -o bin/gs_sim
ARGS="dcachesize=32768,dassoc=4,dblksize=64,icachesize=32768,iassoc=4,iblksize=64,l2=on,l2cachesize=524288,l2assoc=16,l2blksize=64,evict=lru,limit=3"

run() {  # $1 = q
  $QEMU -cpu rv64,v=true,vlen=256 -plugin "$PLUGIN,$ARGS" -d plugin -D logs/n${n}_q$1.log bin/gs_sim $n $1 > /dev/null
}
export -f run; export QEMU PLUGIN ARGS n
seq -1 $((n-1)) | xargs -P "$PAR" -I{} bash -c 'run {}'

out=results/qemu_cache_n${n}.csv
python3 - "$n" > "$out" <<'EOF'
import sys
n=int(sys.argv[1])
def read(q):
    L=open(f"logs/n{n}_q{q}.log").read().splitlines()
    v=L[1].split()
    # core, data_acc, data_miss, dmiss%, insn_acc, insn_miss, imiss%, l2_acc, l2_miss, l2miss%
    return dict(da=int(v[1]),dm=int(v[2]),ia=int(v[4]),l2a=int(v[7]),l2m=int(v[8]))
b=read(-1)
print("n,q,stride_bytes,pairs,data_acc,data_miss,l2_acc,l2_miss,insn")
for q in range(n):
    r=read(q)
    print(f"{n},{q},{(1<<q)*8},{1<<(n-1)},{r['da']-b['da']},{r['dm']-b['dm']},{r['l2a']-b['l2a']},{r['l2m']-b['l2m']},{r['ia']-b['ia']}")
EOF
echo "kaydedildi: $(pwd)/$out"
cat "$out"
