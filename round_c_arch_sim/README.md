# round_c_arch_sim/ (eski adi sim/) — Simülasyon ve binary instrumentation

`gs_sim.c`: gate_sweep v4 ile **aynı kapı döngüsü**; tek q, tek thread, tek uygulama.
`q = -1` sadece başlatmayı çalıştırır; sonuçlardan çıkarılarak tek gate'in sayıları elde edilir.

## 1. QEMU cache plugin (yapıldı, 24 Kasım)

`qemu_cache_sweep.sh <n>`: QEMU user-mode + `libcache.so` (prefetcher YOK).
Model: L1D 32 KiB 4-way, L1I 32 KiB 4-way, L2 512 KiB 16-way, 64 B line, LRU.
QEMU 9.2.0 kaynaktan derlendi (`--target-list=riscv64-linux-user --enable-plugins`);
cross compiler `riscv64-linux-gnu-gcc-14` (gcc 14.2, board ile aynı sürüm).

Sonuçlar: `results/qemu_cache_n15.csv`, `_n20.csv`, `_n24.csv`

- Prefetcher'sız modelde miss sayısı **her q'da aynı** = vektördeki line sayısı
  (n = 24: 2.097.152; n = 20: 131.072). Conflict miss yok.
- Komut sayısı pair başına 37.0 (board counter'ı: 37.06) → cross-compile edilen kod board'dakiyle aynı.
- Board'daki L1 miss ÷ model = prefetcher'ın kaçırdığı oran:
  q = 0–4 ve q ≥ 11: %99.4–99.98 önleniyor; q = 5–8: sadece %60–74; q = 9–10: ~%95–96.

## 2. gem5 (AWS'te)

```bash
# Mac'ten AWS'e kopyala
scp -r ~/reynaz-riscv/round_c_arch_sim/ ubuntu@<AWS-IP>:~/
ssh ubuntu@<AWS-IP>
tmux new -s gem5
bash ~/sim/gem5/aws_kurulum.sh        # paketler + gem5 derleme (~1 saat)
cd ~/sim/gem5 && bash run_sweep.sh     # n=20, q=3..11, 4 prefetcher ayarı
# Mac'e sonuçları çek
scp ubuntu@<AWS-IP>:~/sim/gem5/results/gem5_n20.csv ~/reynaz-riscv/sim/results/
```

Prefetcher ayarları (`PFS`, "l1:l2"): `none:none`, `stride:none`, `none:stride`, `tagged:stride`.
Kalibrasyon: board'da `lat_chase` sonuçları gelince `--l2lat` ve `--mem` ayarlanacak
(q = 0'da ns/pair board'a, 18.9 ns, yakın olmalı).

**Unutma:** iş bitince AWS instance'ını **stop** et.
