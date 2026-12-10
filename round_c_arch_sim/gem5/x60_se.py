# x60_se.py - SpacemiT X60 / K1'e BENZEYEN tek cekirdekli gem5 modeli (SE modu).
# X60'in birebir modeli DEGIL: in-order cekirdek (MinorCPU), board'dan okunan cache
# boyutlari. Amac: prefetcher'i acip kapatarak / turunu degistirerek q = 5-8
# davranisinin mekanizmasini gostermek.
#
# Kullanim:
#   gem5.opt -d m5out/<ad> x60_se.py --bin gs_sim --args "20 7" \
#            --l1pf <tur> --l2pf <tur>
#   <tur>: none | stride | tagged | bop | spp | ampm | dcpt
#
# Model:
#   CPU   : RiscvMinorCPU @ 1.8 GHz
#   L1D   : 32 KiB, 4-way, 64 B line     L1I: 32 KiB, 4-way
#   L2    : 512 KiB, 16-way (tek cekirdek oldugu icin cluster paylasimi yok)
#   Bellek: --mem; istenen model yoksa LPDDR4, o da yoksa DDR4_2400_8x8
#           (gem5 26.0'da LPDDR4 yok -> DDR4_2400_8x8 kullaniliyor)
# Latency degerleri X60 icin belgelenmemis; board'daki lat_chase sonuclarina gore
# --l2lat ve bellek turu ayarlanmali (kalibrasyon).

import argparse
import m5
from m5.objects import *

p = argparse.ArgumentParser()
p.add_argument("--bin", required=True)
p.add_argument("--args", default="20 0")
PF_CHOICES = ["none", "stride", "tagged", "bop", "spp", "ampm", "dcpt"]
p.add_argument("--l1pf", default="none", choices=PF_CHOICES)
p.add_argument("--l2pf", default="none", choices=PF_CHOICES)
p.add_argument("--pfdegree", type=int, default=4)
p.add_argument("--l1lat", type=int, default=3)
p.add_argument("--l2lat", type=int, default=15)
p.add_argument("--mem", default="LPDDR4_3200_2x16")
p.add_argument("--freq", default="1.8GHz")
a = p.parse_args()


def make_pf(kind, deg):
    # stride: PC basina sabit adim; tagged: sonraki line(lar);
    # bop / spp / ampm: page (bolge) icindeki erisim desenine bakan prefetcher'lar;
    # dcpt: PC basina adim farklari (delta) dizisi
    if kind == "stride":
        return StridePrefetcher(degree=deg)
    if kind == "tagged":
        return TaggedPrefetcher(degree=deg)
    names = {"bop": "BOPPrefetcher", "spp": "SignaturePathPrefetcher",
             "ampm": "AMPMPrefetcher", "dcpt": "DCPTPrefetcher"}
    if kind in names:
        cls = getattr(m5.objects, names[kind], None)
        if cls is None:
            have = sorted(n for n in dir(m5.objects) if n.endswith("Prefetcher"))
            raise SystemExit(f"HATA: {names[kind]} bu gem5 surumunde yok. Mevcut: {', '.join(have)}")
        return cls()
    return None  # prefetcher yok (Cache'in varsayilani)


class L1D(Cache):
    size = "32KiB"; assoc = 4
    tag_latency = a.l1lat; data_latency = a.l1lat; response_latency = 1
    mshrs = 8; tgts_per_mshr = 16


class L1I(Cache):
    size = "32KiB"; assoc = 4
    tag_latency = 1; data_latency = 1; response_latency = 1
    mshrs = 4; tgts_per_mshr = 8


class L2(Cache):
    size = "512KiB"; assoc = 16
    tag_latency = a.l2lat; data_latency = a.l2lat; response_latency = 2
    mshrs = 32; tgts_per_mshr = 12


system = System()
system.clk_domain = SrcClockDomain(clock=a.freq, voltage_domain=VoltageDomain())
system.mem_mode = "timing"
system.mem_ranges = [AddrRange("4GiB")]

system.cpu = RiscvMinorCPU()
system.cpu.icache = L1I()
system.cpu.dcache = L1D()
if a.l1pf != "none":
    system.cpu.dcache.prefetcher = make_pf(a.l1pf, a.pfdegree)
system.cpu.icache_port = system.cpu.icache.cpu_side
system.cpu.dcache_port = system.cpu.dcache.cpu_side

system.l2bus = L2XBar()
system.cpu.icache.mem_side = system.l2bus.cpu_side_ports
system.cpu.dcache.mem_side = system.l2bus.cpu_side_ports
system.l2cache = L2()
if a.l2pf != "none":
    system.l2cache.prefetcher = make_pf(a.l2pf, a.pfdegree)
system.l2cache.cpu_side = system.l2bus.mem_side_ports

system.membus = SystemXBar()
system.l2cache.mem_side = system.membus.cpu_side_ports
system.cpu.createInterruptController()
system.system_port = system.membus.cpu_side_ports

system.mem_ctrl = MemCtrl()
# Bellek modeli: gem5 surumleri arasinda sinif adlari degisebiliyor. Istenen yoksa
# once bir LPDDR4 modeli, yoksa DDR4_2400_8x8 secilir; secilen ad log'a yazilir.
_names = sorted(n for n in dir(m5.objects) if n.startswith(("LPDDR", "DDR", "HBM")))
mem_name = a.mem if a.mem in _names else None
if mem_name is None:
    _lp4 = [n for n in _names if n.startswith("LPDDR4")]
    mem_name = _lp4[0] if _lp4 else ("DDR4_2400_8x8" if "DDR4_2400_8x8" in _names else _names[0])
    print(f"UYARI: '{a.mem}' bu gem5 surumunde yok. Mevcut modeller: {', '.join(_names)}")
print(f"bellek modeli: {mem_name}")
system.mem_ctrl.dram = getattr(m5.objects, mem_name)(range=system.mem_ranges[0])
system.mem_ctrl.port = system.membus.mem_side_ports

system.workload = SEWorkload.init_compatible(a.bin)
proc = Process()
proc.cmd = [a.bin] + a.args.split()
system.cpu.workload = proc
system.cpu.createThreads()

root = Root(full_system=False, system=system)
m5.instantiate()
ev = m5.simulate()
print(f"bitti @ tick {m5.curTick()}: {ev.getCause()}")
