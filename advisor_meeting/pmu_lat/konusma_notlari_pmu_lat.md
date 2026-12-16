# Hoca toplantısı: kart üstü ölçümler (PMU, lat_chase, sayaçlı gate_sweep)

Kart: Orange Pi RV2, SpacemiT K1 / X60, 1.8 GHz, performance governor, tek thread çekirdek 0.
Şekiller: `sekil1_yavaslama_miss_maliyet.png`, `sekil2_gecikme_merdiveni.png`, `tablo2_pmu_parmak_izi.png`. Sayılar: `tablo1_qsweep_n24_n20_n15.csv`.

## 1. Ana mesaj (Şekil 1)
- Aynı Rx kapısı, aynı komut sayısı: pair başına **37.06 komut**, L1 erişimi ve dTLB miss sayısı q'dan bağımsız. Yani yavaşlama ek iş ya da TLB değil, **bellek hiyerarşisi**. (ölçüm)
- n=24: q5–6 **+%9–12**, q7 **+%114**, q8 **+%78**, q9'dan sonra tekrar ~%5'in altına iniyor. n=20 neredeyse birebir aynı eğri (+%112 / +%77). (ölçüm)
- Kilit gözlem: q7'de L1 miss sayısı q6'dan **daha az** (768 k vs 836 k), ama süre 2 katı. Miss sayısı süreyi açıklamıyor. (ölçüm)
- Ek miss başına maliyet: q5–6'da **≈20–22 ns** (= ölçülen L2 gecikmesi 19 ns), q7–8'de **≈229–234 ns** (≥ DRAM 172 ns). İki ayrı rejim. (ölçümden hesap)
- **n=15 kontrolü** (vektör 256 KiB, L2'ye sığıyor): aynı miss deseni ama q7 cezası sadece **+%9**, miss başına ≈20 ns. Yani q7–8'deki büyük ceza DRAM'e gitmekten geliyor. (ölçüm + **çıkarım**)

## 2. Gecikme merdiveni (Şekil 2)
- L1 1.1 ns (2 cycle), L2 ≈19 ns (34 cycle), DRAM ≈172–177 ns (page modu), TLB miss dahil 208 → 269 ns. Çekirdek 4 aynı (19 / 171 ns). (ölçüm)
- L2 cluster başına paylaşımlı: 2 thread aynı cluster'da 384 KiB/thread'de 157 ns, farklı cluster'da 38 ns. Thread yerleşimi önemli. (ölçüm)

## 3. PMU parmak izi (Tablo)
- Linux'ta LLC/L2 olayı yok (`ll_rd_miss` = −1), DDR PMU kayıtlı değil. Bu yüzden 0x00–0xff ham olaylarını L1 / L2 / DRAM / SEQ iş yüklerinde taradım; referans olaylar (L1D miss 36 / 1.05 M / 1.05 M / 2.3 k) yöntemin çalıştığını gösteriyor. (ölçüm)
- **0xa3** deseni 4 / 5 / 1.97 M / 16.4 k → **L2 demand miss olabilir. Bu bir ÇIKARIM, doğrulanmadı.** Sorunlar: DRAM'de yükleme başına ≈1.9 sayıyor (sayfa tablosu okumaları?), SEQ sayısı sayfa sayısına (16 384) eşit.
- 0xb9, 0xac, 0x67, 0x6b de aday; 0x67/0x6b cycle'ın ≈1.9 katı sayıyor, açıklanmadı.

## 4. Ölçüm vs çıkarım (paper'da böyle yazılacak)
- Ölçüm: süre, komut sayısı, L1 miss, dTLB miss, gecikme merdiveni, n=15 kontrolü.
- Çıkarım: q7–8'de miss'lerin DRAM'den karşılandığı; sebebin donanım prefetcher'ı olduğu ("aynı 4 KB sayfada iki akış" hipotezi); 0xa3'ün anlamı.

## 5. Açık maddeler (hocaya sorulacak / sıradaki iş)
1. 0xa3'ü lat_chase page modunda doğrula (yükleme başına ≈1 bekleniyor), sonra gate_sweep'e 0xa3/0xb9/0x67 ekleyip q=0–12 için doğrudan L2 miss ölç. Bu, en büyük çıkarımı ölçüme çevirir.
2. q7'de 234 ns, DRAM gecikmesini (172 ns) ≈55 ns aşıyor; write-back veya DRAM row/bank çakışması olabilir, açıklanmadı.
3. q9 bazı koşularda +%255 yavaş (süreç başına, bellek yerleşimine bağlı); sayaçlı koşu q9'u normal yakaladı, yavaş durumda sayaç verisi yok. THP ile tekrar denenmeli.
4. `ddrbw` (ddraxi_mon) aygıtı bulundu, kod hazır (round_d), henüz koşulmadı: DRAM baytını bağımsız ölçebilir.
5. Çekirdek skaler (vektörleştirilmemiş); paper'da açıkça belirtilmeli.
