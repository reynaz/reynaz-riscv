# sim/results — gem5 sonuclari

| Dosya | Icerik |
|---|---|
| `gem5_n20_ozet.csv` | **Ana tablo.** gem5, n = 20, 2 tur x 8 prefetcher ayari x 10 q = 80 satir; her satir TEK bir gate uygulamasi. `sim/gem5/ozet_cikar.py` ile `sim/gem5/runs/gem5_runs_n20.tar.gz` icindeki stats.txt dosyalarindan uretildi |
| `karsilastirma_board_gem5.csv` | q basina board (n = 24, v4_hw_1t, 12 Kasim) ve her gem5 ayarinin q = 0'a gore yavaslamasi |
| `gem5_n20_tur1.csv`, `gem5_n20_tur2.csv` | `run_sweep.sh`'in ham ciktilari (ana tablonun ilk surumu) |
| `gem5_surum.txt` | gem5 commit'i (26.0.0.0, 9d36889) |
| `gs_sim_sha256.txt` | gem5'te calistirilan `bin/gs_sim` binary'sinin hash'i |

Ham gem5 ciktilari (her calistirmanin stats.txt, config.ini, log): `sim/gem5/runs/gem5_runs_n20.tar.gz`

## gem5_n20_ozet.csv sutunlari

Model: RiscvMinorCPU (in-order) @ 1.8 GHz, L1D 32 KiB 4-way, L2 512 KiB 16-way, DDR4_2400_8x8,
n = 20 (8 MiB state vector = 131.072 cache line, 524.288 amplitude pair). Degerler q = -1
(sadece baslatma) calismasi cikarilarak bulunur; bu yuzden bazi kucuk sayilar (birkac yuz) eksi cikabilir.

| Sutun | Anlami |
|---|---|
| `round` | 1: none/stride/next-line; 2: BOP / SPP / AMPM |
| `l1_prefetcher`, `l2_prefetcher` | L1D'de ve L2'de calisan prefetcher (`none`, `stride`, `tagged` = next-line, `bop`, `spp`, `ampm`) |
| `gate_ms`, `ns_per_pair` | Simule edilen gate suresi; pair basina sure (board ile karsilastirma: q = 0'da 18.9 ns) |
| `slowdown_vs_q0_pct` | Ayni ayarda q = 0'a gore yavaslama |
| `l1d_demand_miss` | Programin kendi load/store'larinin L1D miss'leri |
| `l1d_miss_waits_inflight` | Bunlardan, line'i zaten yolda olan (gec kalmis prefetch) miss'ler |
| `l1d_miss_sent_to_l2` | L2'ye yeni istek olarak giden miss'ler |
| `served_by_l2_hit` | ...L2'de bulunanlar (ucuz) |
| `served_by_l2_inflight` | ...L2'de yolda olan bir prefetch'e eklenenler |
| `served_by_dram` | ...RAM'e gitmek zorunda kalanlar (pahali) |
| `l1d_avg_miss_latency_ns`, `l2_avg_miss_latency_ns` | Gate sirasindaki ortalama miss suresi (L2: programdan gelen istekler) |
| `l2_miss_all_requestors` | L2 miss, prefetcher istekleri dahil (her line her gate'te bir kez RAM'den gelir, bu yuzden ~131 bin civari) |
| `l1_pf_*`, `l2_pf_*` | Prefetch istekleri: gonderilen, ise yarayan, gec kalan |
| `dram_read_MB`, `dram_write_MB` | RAM'den okunan / RAM'e yazilan veri (her ayarda ~8.39 MB = vektorun bir kati) |
| `sim_cycles`, `instructions` | Cycle ve komut sayisi (37 komut / pair) |
