# Tur D: gerçek DRAM → CPU bant genişliği

Hoca 1'in isteği: gate_sweep'te **hesaplanan** etkin bant (2·2ⁿ·8 B / süre) yerine RAM'den
CPU'ya **gerçekten gelen** baytı ölçmek.

## Nasıl ölçülüyor

Kartta core PMU dışında perf'e kayıtlı bir DDR PMU yok (Tur A `pmu_kesif`), ama
`c0058500.ddraxi_mon` aygıtı SpacemiT'in `spacemit-ddraxi-mon` sürücüsüyle `/dev/ddr_bw`
karakter aygıtını açıyor. Sürücü kaynağı: `drivers/soc/spacemit/ddr-bw/spacemit_ddrbw.c`
(SpacemiT Bianbu linux-6.6). İki bağımsız sayaç grubu veriyor:

1. **AXI port monitörü, master = CPU:** CPU kümelerinin DRAM'den okuduğu ve yazdığı bayt
   (16 B birim). Ekran, GPU vb. ayrı master olduğu için sadece CPU trafiği. → `cpu_rd_*`, `cpu_wr_*`
2. **Bellek denetleyicisi (DDRC) komut sayacı:** tüm sistemin okuma+yazma komutu × burst
   (genelde 64 B). → `ddrc_*`

`ddrbw.h` bu arayüzü sarar; `ddrbw_mon` kalibrasyon ve herhangi bir komutu izleme;
`gate_sweep_ddr` gate_sweep v4 ile aynı Rx kernel'ini her q için DDR penceresiyle çalıştırır.

## Çalıştırma

```
cd ~/reynaz-riscv && bash round_d_dram_bw/scripts/run_round_d.sh
```

~5–8 dk. `/dev/ddr_bw` sadece root okunabiliyorsa script bir kez `sudo chmod a+r` ister
(yeniden başlatınca eski haline döner).

## Sütunlar (gate_sweep_ddr)

| sütun | anlamı |
|---|---|
| `model_GBps` | eski hesap: 2·vektör / süre (varsayım: her bayt bir kez okunur, bir kez yazılır) |
| `cpu_rd_GBps` | **ölçülen RAM→CPU** okuma bant genişliği |
| `cpu_wr_GBps` | ölçülen CPU→RAM yazma |
| `ddrc_GBps` | denetleyicinin gördüğü toplam (tüm sistem) |
| `rd_ratio` | kapı başına okunan bayt / vektör boyutu. 1.0 = ideal; >1 = aynı veri RAM'den birden fazla kez geliyor |

## Önce kontrol edilecek

`calib_*.csv`: 256 MiB × 4 okuma → `cpu_rd_MB` ≈ 1074 olmalı. Tutmuyorsa (ör. 4× veya 1/16×)
birim hatası var; diğer sonuçlar o oranla düzeltilir.
