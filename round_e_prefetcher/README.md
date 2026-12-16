# Tur E: Kartın prefetcher modeli, prefetcher aç/kapat, blocking ve q=7–8

Cuma toplantısındaki üç istek:
1. Kartın prefetcher tipini bulan programlar (prefetcher olmasa yavaş olacağını bildiğimiz desenler) ve bu sırada L1 miss'lere tekrar bakmak.
2. Prefetcher'ı kapatıp açmak: root yeter mi, diğer hoca ne yapmalı? → **`firmware/README.md`**
3. Blocking q=7–8 yavaşlamasını düzeltiyor mu; ne prefetcher'ın ne blocking'in düzeltebildiği bir erişim var mı? (varsa paper'da prefetcher önerisi)

## Çalıştırma

Dosyaları repoya kopyala (`~/reynaz-riscv/round_e_prefetcher/`), sonra kartta:
```
cd ~/reynaz-riscv && bash round_e_prefetcher/scripts/run_round_e.sh
```
~5–8 dk, tek çekirdek (çekirdek 0), diğer kullanıcıları az etkiler. `N=24 bash ...` ile gate testleri n=24'te koşar (~4 kat uzun). Sonuçlar `round_e_prefetcher/results/<tarih>/`.

PMU: `perf` gerekmiyor. Program kendi sayaçlarını `perf_event_open` ile, sadece kullanıcı modunda açıyor (paranoid=2'de izinli; Tur A'daki `GS_HWCNT` ile aynı yol). Sayaçlar: cycles, instructions, **L1D read miss**, dTLB read miss ve ham olaylar `0xa3, 0xb9, 0xac` (L2 miss/erişim adayları; anlamları Tur A'dan çıkarım, doğrulanmadı). Başka ham olay için `PF_RAW="0xa3,0x67"`.

## 1) `pf_probe`: prefetcher tipini ayırt eden testler

Sıralı (in-order) X60'ta yüklenen değer kullanılınca çekirdek bekler. Prefetcher yoksa her yeni satır ≈ DRAM gecikmesi (~172 ns, Tur A). Prefetcher deseni tanıyorsa satır başına birkaç ns ve **L1D miss/satır ≈ 0**.

| test | ne değişiyor | sonuç nasıl okunur |
|---|---|---|
| `stride` | tek akış, adım S = 8 B … 16 KB, negatifler de var | S≤64 hızlı, S≥128 yavaş → **next-line**. S=128…2048 de hızlı → **stride prefetcher**; hızlı kalan en büyük S = yakalanan en büyük stride. Negatif S de hızlı → azalan yönü de tanıyor. S≥4096 her erişim yeni sayfa: hızlıysa sayfa sınırını geçiyor (nadir). |
| `runs` | R bayt oku, R bayt atla (R = 128 B…64 KB) | Gate'in **tek** akışının deseni. miss/satır ≈ (eğitim için kaybedilen satır)/(R/64). Küçük R'de yüksek, büyük R'de ~0 olmalı. |
| `pair` | gate_sweep'in birebir i / i+2^q deseni, q=3…13, salt okuma (`ro`) ve oku-yaz (`rw`) | Hesap yok, sadece bellek deseni. Burada da q=5–8'de miss/satır ve süre artıyorsa yavaşlama **prefetcher'ın deseni**, Rx hesabı değil. `runs` aynı R'de iyi ama `pair` kötüyse sebep **aynı 4 KB sayfada iki akış** (Tur A hipotezi) olur. `ro` iyi `rw` kötüyse yazma (write-back) payı. |
| `streams` | K bağımsız sıralı akış (K=1…32), round-robin | Hızlı kalan en büyük K = prefetcher'ın **takip edebildiği akış sayısı** (tablo boyutu). |
| `chunks` | C baytlık parçalar rastgele sırada, içi sıralı (C=512 B…64 KB) | Parça başına miss = **eğitim uzunluğu**. C=8 KB'ta parça başına miss C=4 KB'ın ~2 katıysa prefetcher **4 KB sayfa sınırında duruyor**. THP koşusunda (`-H`) bu fark kalkıyorsa sınır sanal sayfaya bağlı değil, fiziksel bitişikliğe bağlı. |
| `chase` | bağımlı işaretçi kovalama: `seq64`, `str256`, `rand` | `rand` = hiçbir prefetcher'ın yardım edemediği **irregular kontrol** (taban gecikme). `seq64` hızlıysa prefetcher adres desenine bakıyor (bağımlı yüklemede bile). |
| `gather` | bağımsız rastgele yüklemeler | `rand` chase'ten belirgin hızlıysa çekirdek miss'leri üst üste bindirebiliyor (MLP var). Yakınsa in-order çekirdek miss'leri **seri** bekliyor; bu, blocking'in X60'ta neden işe yaradığının mekanizması. |

Sütunlar: `ns_per_line`, `l1d_miss_per_line` (asıl göstergeler), `raw_a3_per` (erişim başına L2 miss adayı).

## 3) `gate_pf`: blocking q=7–8'i düzeltiyor mu?

`gate_pf q 22`: gate_sweep ile **aynı** Rx çekirdeği, hedef q=0…12.

| mod | anlamı |
|---|---|
| `base` | her kapı tam vektör geçişi |
| `blk` | cache blocking, 64 KB parça (b=13); parça L2'deyken G kapının hepsi |
| `blk_touch` | blk + parçaya kapıdan önce **sıralı bir okuma** (prefetcher'ın en iyi bildiği desen) |
| `swpf` | base + yazılım prefetch (`prefetch.w`, Tur A'da kartın uyguladığı ölçüldü), 16 satır ileri |
| `blk_swpf` | blk + ilk kapıda yazılım prefetch |

**G=1** (iki global kapı arasında tek yerel kapı): blocking'in hiçbir faydası olamaz, çünkü veri yine bir kez DRAM'den gelmek zorunda. **G=4**: blocking'in normalde kazandırdığı durum. Kritik nokta: blocking'de bile parçanın DRAM'den **ilk** gelişi q desenine göre olur. q=7'de prefetcher bu deseni kaçırıyorsa ilk dokunuş yine yavaştır.

Beklenen tablo (hipotez, ölçülecek):
- `blk` G=4'te q=7'nin kapı başı süresi düşer ama `slow_vs_q0_pct` hâlâ belirgin kalır (ilk dokunuş cezası 4 kapıya bölünür, kaybolmaz).
- `blk_touch` / `swpf` q=7–8 cezasını büyük ölçüde siler. Siliyorsa: **sorun bant genişliği değil, prefetcher'ın deseni tanımaması**; çözüm de ucuz (sıralı ön dokunma ya da yazılım prefetch).
- Hiçbiri silemiyorsa (örneğin swpf'te bile miss/satır yüksek): q=7 deseninde DRAM tarafında başka bir etki var (bank/row çakışması; Tur A'daki 234 ns > 172 ns farkı).

`gate_pf k 22`: **birleştirilmiş k-qubit kapı** (gate fusion, k=3–4 → aynı anda 8–16 akış). Hedef kümeleri: düşük (0,1,2), kötü bölge (5,6,7 / 6,7,8 / 5,6,7,8), yüksek (9,10,11 / 8,9,10,11), karışık (1,5,9 / 2,7,12 / 3,6,9,12). Gerçek bir simülatör optimizasyonu olan fusion, prefetcher'ın akış tablosunu doldurur. `streams` testindeki akış sınırı aşılınca, birleştirilmiş kapı tek tek kapılardan daha az trafik yapsa bile prefetcher'ı kör edebilir. Bu, "prefetcher-aware fusion" ya da donanım önerisi için aday bulgu.

Doğruluk: `gate_pf check` bütün modların base ile **bit-bit aynı** sonucu verdiğini kontrol ediyor (script başta çalıştırıyor; QEMU'da geçti).

## Paper için "prefetcher önerisi" ne zaman haklı?

Hocanın dediği bulgu şu üç koşul birlikte sağlanırsa var:
1. `pair`/`gate_pf base`'te q=5–8 cezası, `runs` testinde aynı uzunlukta tek akışta yok (yani iki akış / aynı sayfa problemi),
2. `blk` (G=1 ve G=4) bu cezayı kaldırmıyor,
3. `chunks`/`streams` prefetcher'ın sınırını (sayfa başına tek akış ya da az akış) gösteriyor.

O zaman öneri somut olur: **sayfa (region) başına birden çok akış izleyen** bir prefetcher (literatürde bölge tabanlı SMS/AMPM tipi; gem5 taramasında AMPM vardı) ya da yazılım tarafında ucuz alternatif olarak `blk_touch`/`swpf`. `blk_touch`/`swpf` cezayı silerse bu da paper'da "donanım önerisi + bugün uygulanabilir yazılım çözümü" olarak yazılır.

Dürüst not: state-vector erişimi aslında düzenli (afin). Gerçekten irregular olan (`chase rand`, `gather`) hiçbir prefetcher'ın düzeltemeyeceği kontrol durumu. Asıl bulgu adayı "düzenli ama prefetcher'ın tanımadığı desen" (q=5–8, k-qubit fusion).

## Prefetcher kapalı koşu (2. madde)
`/proc/x60_pf` varsa script `pf_probe all` ve `gate_pf q`'yu prefetcher kapalıyken tekrarlar (`*_pfoff_*.csv`). Bu, "prefetcher'sız model" (QEMU'daki miss = satır sayısı) ile kartı doğrudan karşılaştırmayı sağlar ve q=0–4 / q≥11'in neden hızlı olduğunu kanıtlar. Kurulum: `firmware/README.md`.
