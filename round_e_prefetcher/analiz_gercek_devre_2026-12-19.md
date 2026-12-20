# Gerçek devre ölçümü (Tur E-b), 19 Aralık 2026

Kart: Orange Pi RV2 (SpacemiT K1, X60 @ 1.8 GHz), performance governor, yük 0.
Klasör: `round_e_prefetcher/results/2026-12-19_devre/`.

## 0. Doğruluk
`dogruluk_212622.txt`: **48 testten 0 hatalı.** Kartta, -T dahil tüm varyantlar
Tur B referans çıktılarıyla aynı sonucu veriyor. Makalede kanıt olarak bu dosya kullanılır.
(`dogruluk_212326.txt` devre dosyaları karta kopyalanmadan önceki çalıştırmadır, yok sayılır.)

## 1. Devreler, n=20, medyan süre (ms), 3 tekrar
Tekrarlar arası fark neredeyse hep %1'in altında (tek istisna random 1t B13: %4).
Bu yüzden %3 üzeri farklar gerçek.

| devre | thread | base | T | R78 | B13 | B13T | B13R78 |
|---|---|---|---|---|---|---|---|
| grover | 1 | 7252 | **6448 (−11%)** | 7406 (+2%) | 6279 | 6281 | 6636 |
| grover | 4 | 2112 | 2038 (−3.5%) | 2349 (+11%) | 1724 | 1715 | 1844 |
| grover | 8 | 2132 | 2141 (0%) | 2098 | 1289 | 1278 | 1381 |
| qft | 1 | 2215 | 2195 (−1%) | 2071 (−6.5%) | 1844 | 1844 | 1891 |
| qft | 4 | 655 | 607 (−7%) | 614 | 483 | 485 | 496 |
| qft | 8 | 477 | 475 | 499 | 284 | 284 | 291 |
| random | 1 | 2883 | 2791 (−3%) | 2818 | 2799 | 2675 | 2737 |
| random | 4 | 971 | 983 | 969 | 779 | 779 | 765 |
| random | 8 | 928 | 983 (+6%) | 960 | 538 | 536 | 543 |

Varyantlar: T = 7. ve 8. qubitte ön okuma (pre-touch), R78 = 7–8 qubitlerini yeniden eşleme,
B13 = blocking (blok 13 qubit), birleşimler ise ikisi birlikte.

Çıkarımlar:
1. **Blocking, Tur B'yi tekrar üretiyor.** 1 thread'de 1.15–1.18×, 8 thread'de 1.65–1.72× hız.
2. **Pre-touch (T), blocking yokken işe yarıyor.** En büyük kazanç Grover 1t'de: −11%.
   Grover'ın 590 adımının yalnızca 52'si ön okumalı (`touch_adim`). Yani adımların %9'una
   dokunmak toplam süreyi %11 azaltıyor. Bu, o adımların gerçekten çok pahalı olduğunu gösteriyor.
3. **8 thread'de T'nin etkisi kayboluyor.** Bu düzeyde bant genişliği sınırı devreye giriyor
   ve ön okuma ek trafik oluyor (random 8t: +6%).
4. **Blocking açıkken T neredeyse hiçbir şey değiştirmiyor.** Sebep sayılarda görülüyor:
   Grover B13'te ön okumalı adım sayısı 0, QFT'de 1, random'da 4. Blocking, 7–8 hedefli kapıları
   zaten blok içine alıyor, yavaş tam geçiş kalmıyor. Tek fark random 1t'de (−2.8…−4.4%).
5. **Remapping (R78) tutarsız.** QFT 1t'de −6.5% kazandırıyor, Grover 4t'de +11% kaybettiriyor.
   Blocking ile birlikte (B13R78) her yerde B13'ten biraz daha kötü (+1–7%).
   Sonuç: yeniden eşleme bu sorun için güvenilir bir çözüm değil.

## 2. Birleştirilmiş kapı (k-qubit fusion), `gate_pf_k_n22_212622.csv`
n=22, k=3 ve k=4 qubitlik birleşik kapılar. ms/kapı:

| hedefler | base G1 | swpf | blk | blk_touch |
|---|---|---|---|---|
| 0,1,2 (referans) | 172.8 | 176.6 | 171.9 | 176.1 |
| 5,6,7 | 190.7 (+10%) | 183.9 | 177.7 | 179.7 |
| 2,7,12 | 213.9 (+24%) | 211.4 | 186.9 | **179.0** |
| 9,10,11 | 256.1 (**+48%**) | 268.4 (daha kötü) | 206.8 | **187.4 (+8%)** |
| 8,9,10,11 (k=4) | 245.2 (+18% / 207'ye göre) | 275.8 (daha kötü) | 222.2 | 220.7 |

Çıkarımlar:
- Birleşik kapıda yavaşlık kaybolmuyor, **yukarı kayıyor**. En kötü küme 9–11 (+48%).
  Kapı birden çok qubite yayıldığında erişim adımı büyüyor ve prefetcher'ın sınırı
  (≥3 KB adım ya da çok sayıda akış) aşılıyor.
- **blk_touch bunu L2 düzeyine indiriyor:** 9–11'de +48%'den +8%'e. Tur E'deki tek kapı sonucuyla aynı.
- **Yazılım prefetch (swpf) 9–11'de işi kötüleştiriyor** (+5%, k=4'te +12%), dTLB kaçırması
  25 kat artıyor (0.002 → 0.052). Büyük adımlı ön getirme sayfa sınırını aşıyor.
- Sağlama toplamları (checksum) mod içinde aynı. Hesap değişmiyor, yalnızca süre değişiyor.

## 3. Sayaçsız adım (stride) testi, `pf_probe_stride_nopmu_212622.csv`
PMU kapalıyken alınan değerler Tur E ile aynı:
- 128 B–1.5 KB arası adım: 17–27 ns/satır, prefetcher gizliyor.
- 2 KB: 42 ns, geçiş bölgesi.
- ≥3 KB: 198–231 ns, DRAM, prefetch yok.
- Negatif yönde de aynı.

Sonuç: **sayaçlar ölçümü bozmamış.** Tur E'deki prefetcher modeli geçerli.

## Danışmanın 3. sorusuna net cevap
- Blocking yavaşlığı azaltıyor ama gidermiyor. Birleşik kapıda en kötü kümede hâlâ +20% kalıyor.
- Ne donanım prefetcher'ının ne de blocking'in kurtardığı erişim deseni gerçekten var:
  tek kapıda G=1 ile q7–8, birleşik kapıda ise 9–11 kümesi.
- Yazılım prefetch bu deseni düzeltmiyor, hatta kötüleştiriyor.
- Sıralı ön okuma (pre-touch), tam olarak kayıp akışın "eğitimini" yaptığı için düzeltiyor.
  Önerilecek prefetcher de bunu donanımda yapmalı: sayfa içinde, birbirine karışan
  iki akışı ayrı ayrı tanıyıp sayfa sınırını önceden geçebilmeli.
