# Sunum hazırlık notları: projenin baştan sona özeti

21 Aralık 2026 final sunumu için. Sunum İngilizce; bu notlar konuyu Türkçe kavramak için.
Sunumdaki slayt numaraları köşeli parantez içinde verildi, örneğin [S2].

## 1. Ne simüle ediyoruz? [S2]
n qubitlik bir kuantum devresinin durumu, 2ⁿ tane karmaşık sayıdan (amplitüd) oluşan bir dizidir. Buna **durum vektörü** denir. n=22'de yaklaşık 4 milyon amplitüd var; her biri 8 bayt, toplam 32 MB.

Bir kapıyı (örneğin Rx) **hedef qubit q**'ya uygulamak şu demektir: dizide birbirinden **2^q konum uzak** olan amplitüd çiftlerini okuyup yeni değerlerini yazmak.
- q=0'da çiftler yan yana durur.
- q=7'de aralarında 128 amplitüd (1 KB) vardır.
- q=8'de bu mesafe 2 KB olur.

Hesap her q için aynıdır; değişen tek şey **belleğe hangi sırayla eriştiğimizdir**.

Ölçüm (n=22, tek çekirdek, kapı başına süre):

| hedef qubit | süre | q=0'a göre |
|---|---|---|
| q=0 | 39.3 ms | taban |
| q=7 | 83.4 ms | +%112 |
| q=8 | 69.6 ms | +%77 |
| diğerleri | — | en fazla +%12 |

## 2. Kart neden önemli? [S4]
Orange Pi RV2'deki X60 çekirdeği **sıralı (in-order)** çalışır: beklediği veri bellekten gelmeden ilerleyemez.
- Bir satır L2'den gelirse yaklaşık 19 ns, DRAM'den gelirse yaklaşık 172 ns sürer. Arada yaklaşık 9 kat fark var.
- Çekirdek aynı anda çok az kaçırmayı örtüştürebiliyor (yaklaşık 1.6). Bunu iki ölçümü karşılaştırarak gördük:
  - **Bağımsız okuma:** Adresler rastgele ama hepsi önceden biliniyor. Okuma başına 227 ns.
  - **Bağımlı zincir (pointer chasing):** Her adres bir önceki okumadan geliyor. Okuma başına 361 ns.

Bu yüzden performansı büyük ölçüde **donanım prefetcher'ı** belirliyor. Prefetcher, erişim desenini tahmin edip veriyi önceden getiren donanım birimidir.

## 3. Çalışma akışı (turlar) [S3]
- **Tur 0 (28 Ekim – 12 Kasım):** Rx kapısını her qubit'e uyguladık (gate_sweep), ayrıca STREAM ile bant genişliğini ölçtük. **q=7–8'deki yavaşlamayı burada bulduk.**
- **Tur C (24 Kasım – 5 Aralık):** Önbelleği QEMU'da **prefetcher olmadan** simüle ettik. Her q'da kaçırma sayısı aynı çıktı, yani sorun önbellek çakışması değil. Kartta ise prefetcher q=5–8'de kaçırmaların yalnızca %60–74'ünü önleyebiliyor; diğer qubitlerde bu oran %99'un üstünde. Böylece şüphe prefetcher'a döndü.
- **Tur A (29 Kasım):** L2 ve DRAM gecikmesini ölçtük, donanım sayaçlarını (PMU) kurduk, yazılım prefetch'i denedik.
- **Tur B (9 Aralık'tan itibaren):** Gerçek devrelere geçtik: QFT, Grover ve rastgele devre. Blocking, qubit yeniden eşleme ve AoS/SoA veri düzenlerini denedik. Blocking belirgin biçimde hızlandırdı.
- **Tur D (10 Aralık'tan itibaren):** DRAM'den CPU'ya gerçekten gelen baytı, kartın bellek denetleyicisi monitörüyle (`/dev/ddr_bw`) ölçtük.
- **Tur E (16–19 Aralık):** Üç araştırma sorusunu cevapladık. Sunumun ana kısmı bu tur.

## 4. Tur E: üç soru [S5]

### Soru 1: Prefetcher ne tür? [S6, S7]
`pf_probe` adlı mikrobenchmark'larla ölçtük. Örneğin stride testi, büyük bir diziyi sabit adımlarla (stride) okuyor. Grafikteki her çubuk, bir 64 baytlık önbellek satırını getirmenin ortalama süresi.
- **1.5 KB'ye kadar:** Her adım 15–27 ns sürüyor, yani L2 düzeyinde; prefetcher veriyi önceden getiriyor. Sadece bir sonraki satırı getiren basit bir prefetcher (next-line) olsaydı, 128 B adımda bile yaklaşık 170 ns görürdük. Demek ki bu bir **stride prefetcher**.
- **2 KB:** 42 ns. Sayfada yalnızca 2 erişim kalıyor, kısmen gizleniyor.
- **3 KB ve üstü:** Yaklaşık 200 ns, yani prefetch hiç yok. Prefetcher'ın deseni öğrenmesi için **bir 4 KB sayfa içinde 2–3 erişim** gerekiyor.
- **Yön ve akış sayısı:** Artan ve azalan yönde aynı çalışıyor. Aynı anda 8–12 akışı takip ediyor; 16 akışta TLB taşıyor, 24 ve üstünde prefetch çöküyor.
- **Her yeni akışın bedeli:** Yaklaşık 3 kaçırma (≈0.8 µs) ısınma süresi.
- **L1 sorusu:** Prefetcher veriyi çoğunlukla L2'ye getiriyor. Bu yüzden L1 kaçırma sayısı tek başına yanıltıcı: L1 kaçırması yüksek görünürken süre iyi olabiliyor.
- **Sayaçlar ölçümü bozuyor mu?** Hayır. Sayaçlar kapalıyken (PMU_OFF=1) de aynı sonuç çıktı.

### Neden q=7–8? [S8]
Kapı aynı anda iki yarıyı okur: A bölümünü ve ondan 2^q uzaktaki B bölümünü.
- **q=7:** Bir 4 KB sayfa içinde A ve B koşuları, 1 KB'lık parçalar hâlinde sırayla diziliyor (A B A B). Her koşu, prefetcher öğrenmeye fırsat bulamadan bitiyor; bir sonraki koşu yeni bir akış gibi görünüyor. Tek akış 35 ns sürerken iki akış birlikte 106 ns sürüyor.
- **q=8:** Koşu 2 KB. Sayfaya sadece 2 erişim düştüğü için tek akış bile kurtulmuyor (109 ns).
- **q=10:** Koşu sayfadan büyük, prefetcher yine kazanıyor (31 ns).
- **q=9:** Süreçten sürece değişti. Yavaş durumda sayaçlarla her satırın DRAM'den geldiğini yakaladık.

### Soru 2: Prefetcher kapatılabilir mi? [S9]
- **Anahtar:** MSETUP adlı CSR'ın (0x7c0) 5. biti (PFE).
- **Neden root yetmiyor:** Bu bit yalnızca **makine modunda (M-mode)** yazılabiliyor. RISC-V'de üç ayrıcalık seviyesi var: programlar U-mode'da, Linux çekirdeği S-mode'da, firmware (OpenSBI) M-mode'da çalışıyor. Root, S-mode'u tamamen kontrol eder ama M-mode'a erişemez.
- **Yol:** OpenSBI'ye bu biti yazan özel bir SBI çağrısı eklemek ve onu çağıran küçük bir kernel modülü yüklemek.
- **Durum:** Yama ve modül hazır. Ama OpenSBI kartın SPI flash'ında duruyor ve kart okulun ortak kartı; yanlış bir yazma kartı açılmaz hâle getirebilir. Bu yüzden firmware'i karta yazmadık.

### Soru 3: Blocking düzeltiyor mu? [S10]
Modlar:
- **base:** Kapı tüm 32 MB vektörü baştan sona tarıyor.
- **blocking:** Vektörü L2'ye sığan parçalara (2^13 amplitüd) bölüyor ve bir parçaya G kapı uyguladıktan sonra bir sonrakine geçiyor. Tabloda G=4.
- **yazılım prefetch (SW prefetch):** `prefetch.w` komutuyla 16 satır ilerisini önceden istemek; blocking yok.
- **ön okuma (pre-touch):** Parçayı önce sıralı okumak, sonra kapıları uygulamak. Sıralı okuma prefetcher'ın tanıdığı bir desen olduğu için veri hızla L2'ye geliyor.

| q=0'a göre yavaşlama | base | blocking | yazılım prefetch | blocking + ön okuma |
|---|---|---|---|---|
| q=7 | +%112 | +%33 | +%85 | +%9 |
| q=8 | +%77 | +%23 | +%15 | +%7 |

- **Blocking** cezayı azaltıyor ama bitirmiyor. Kalan kısım, parçanın DRAM'den ilk gelişi.
- **Yazılım prefetch** q=8'i düzeltiyor, q=7'yi düzeltmiyor. Nedenini henüz bilmiyoruz.
- **Kritik durum G=1:** İki global kapı arasında tek bir yerel kapı varsa, blocking'in tekrar kullanacağı veri yok. Blocking'in sınırı burası. Ön okuma burada bile q=7'yi %32 hızlandırıyor (83 ms → 57 ms).
- **Ön okumanın bedeli:** İyi qubitlerde %29 yavaşlatıyor. Bu yüzden yalnızca q=7–8'de açıyoruz.

### Birleşik kapı (fusion) [S11]
Gerçek simülatörler kapıları birleştiriyor; örneğin üç kapı yerine tek bir 3-qubit kapı uygulanıyor. Burada yavaşlık kaybolmuyor, **daha yüksek qubitlere kayıyor**. q0–1–2 kümesine göre:

| hedefler | base | yazılım prefetch | blocking | blocking + ön okuma |
|---|---|---|---|---|
| 9, 10, 11 | +%48 | +%55 | +%20 | +%8 |
| 2, 7, 12 | +%24 | +%22 | +%8 | +%4 |

Yazılım prefetch işi kötüleştiriyor: büyük adımlı ön getirme sayfa sınırını aşıyor ve dTLB kaçırmaları 25 kat artıyor.

## 5. Gerçek devreler (n=20, 19 Aralık) [S12, S13]
- **Doğruluk:** Kartta 48 testin 48'i geçti. Aynı süreç içindeki tekrarlar arasındaki fark %1'in altında; ama yeni süreçler arasında ±%7 fark olabiliyor (aşağıya bak).
- **Blocking:** 1 thread'de 1.03–1.20×, 8 thread'de 1.65–1.72× hızlandırıyor.
- **Ön okuma (blocking olmadan):** Grover'da 1 thread'de yaklaşık **%4** kazandırıyor. Grover'ın 590 adımından yalnızca 52'si q=7–8'i hedefliyor.
  - İlk ölçümde (19 Aralık) bu kazanç %11 görünmüştü. 20 Aralık'ta anlaşıldı ki o karşılaştırma yavaş moddaki bir base ile hızlı moddaki bir ön okumayı karşılaştırıyordu; düzeltildi.
- **Çalıştırmadan çalıştırmaya iki mod (20 Aralık, 5 yeni süreç):** Grover base her yeni süreçte ya ≈6.70 s ya da ≈7.22 s çıkıyor (±%7). Ön okuma da aynı şekilde ≈6.42 s ya da ≈6.94 s. Aynı süreç içindeki tekrarlar %1'in altında farklı. Sebep henüz bilinmiyor: fiziksel sayfa yerleşimi ya da thread'in hangi çekirdek kümesine düştüğü olabilir (sabitlenmiş çekirdekle test edilmeli). Bu yüzden 1 thread'deki %7'den küçük farklara birkaç yeni süreç olmadan güvenmiyoruz.
- **Blocking:** Her çalıştırmada ≈6.22 s, yani iki moddan da hızlı. 8 thread'deki 1.65–1.72× hızlanma bu değişkenlikten çok büyük, sağlam.
- 8 thread'de ön okumanın etkisi kalmıyor, çünkü bellek bant genişliği doluyor.
- **Blocking açıkken ön okuma:** Neredeyse iş kalmıyor. Ön okumalı adım sayısı Grover'da 0, QFT'de 1, rastgele devrede 4. Blocking, q=7–8 kapılarını zaten blok içine alıyor.
- **Qubit yeniden eşleme (q=7–8'i başka yere taşımak):** QFT 1 thread'de %6.5 kazandırıyor, Grover 4 thread'de %11 kaybettiriyor. Güvenilir bir çözüm değil.

## 6. Sonuç ve öneri [S14, S15]
**Danışmanın 3. sorusu:** "Blocking q=7–8'i genel olarak çözüyor mu? Çözmüyorsa prefetcher önerisi sunarız."

**Cevap: büyük ölçüde çözüyor, ama tamamen değil.**
- **Gerçek devrelerde:** q=7–8 kapıları blok içine düşüyor ve sorun neredeyse kayboluyor. 8 thread'de 1.65–1.72× hızlanma var.
- **Kalan kayıp:** Tek kapıda +%33 (q=7) ve +%23 (q=8), birleşik kapıda +%20. Hepsi verinin DRAM'den ilk gelişinde oluşuyor; prefetcher orada deseni tanımıyor.
- **Geri alınabilir:** Sıralı ön okuma kalan kaybı +%8–9'a (L2 düzeyi) indiriyor.

**Öneri: koşuyu tanıyan (run-aware) stride prefetcher [S15]**
- **Sorun:** q=7'de desen "16 satır (1 KB) oku, 1 KB atla". X60 her koşuyu yeni akış sanıyor, yaklaşık 3 kaçırmayla yeniden öğreniyor ve koşu bitiyor.
- **Tasarım:** Akış tablosundaki her kayda iki alan ekleniyor: **koşu uzunluğu** ve **atlama mesafesi**. Prefetcher deseni bir kez öğreniyor. Koşunun sonuna yaklaşınca bir sonraki koşunun başını (adres + atlama) önceden getiriyor ve deseni bir sonraki sayfaya taşıyor.
- **Beklenen etki:** Ön okumanın yazılımda gösterdiği +%33 → +%9. Kod değişikliği gerekmiyor ve ön okumanın iyi qubitlerdeki %29'luk bedeli ödenmiyor.
- **Dürüstlük notu:** Delta desenlerini öğrenen prefetcher'lar zaten var: VLDP (MICRO 2015), Signature Path/SPP (MICRO 2016), Best-Offset (HPCA 2016). Katkımız "yepyeni bir prefetcher" değil. Katkımız şu: X60'ın tek seviyeli stride prefetcher'ının bu deseni kaçırdığını ölçmek, nedenini göstermek ve kaybın geri alınabildiğini kanıtlamak.
- **Doğrulama (gelecek iş):** Tur C'deki gem5 kurulumunda önce gem5'in hazır stride, Best-Offset ve SPP prefetcher'larını denemek. Hiçbiri deseni yakalamazsa run-aware tasarımı eklemek.

## 7. Canlı demo [S17]
Kartta:
```
cd ~/reynaz-riscv && bash round_e_prefetcher/scripts/demo.sh
```
- **Part 1:** Stride tablosu. 1.5 KB'ye kadar ≈15–27 ns ("hidden by prefetcher"), 2 KB ≈42 ns ("partly hidden"), 3 KB ve üstü ≈200 ns ("NOT prefetched").
- **Part 2:** Grover n=20, 1 thread, çekirdek 0. Base (≈6.7 ya da ≈7.2 s) ile blocking (≈6.2 s) karşılaştırılıyor. Ön okuma, iki mod yüzünden canlıda base'ten yavaş görünebileceği için demodan çıkarıldı.

Önce `uptime` ile kartın yüküne bak; kart ortak olduğu için başkası çalışıyorsa sayılar değişebilir.

## 8. Gelecek iş [S18]
- **Prefetcher kapalı/açık karşılaştırması:** Firmware değişikliği gerekiyor; ortak kartta denenmedi.
- **Yazılım prefetch:** q=7'de neden başarısız olduğunu bulmak için mesafe taraması (4, 8, 32, 64 satır).
- **Büyük sayfa (THP):** Kernel'de yok, denenemedi.
- **İki çalıştırma modu:** Grover base 6.70 s ya da 7.22 s. Sayfa yerleşimi mi, çekirdek kümesi mi? Sabitlenmiş çekirdekle test.
- **Daha büyük devreler:** n=24 ve SoA veri düzeni.
- **gem5'te değerlendirme:** Önce hazır stride, Best-Offset ve SPP; sonra run-aware tasarım.
- **Düzeltme:** Tur A'da 0xa3 sayacını "L2 kaçırması" diye etiketlemiştik; aslında dTLB kaçırması.

## 9. Sorulabilecek sorular ve kısa cevaplar
- **"Komut sayısı q'ya göre değişmiyor mu?"** Sayaçla ölçtük; q'lar arasında %0.2'den az değişiyor.
- **"L1 kaçırmasına neden bakmıyorsunuz?"** Prefetcher veriyi L2'ye getiriyor; L1 kaçırması yüksekken süre iyi olabiliyor. Bu yüzden satır başına süreye bakıyoruz.
- **"Sayaçlar ölçümü bozmuyor mu?"** Sayaçlar kapalıyken de aynı sonucu aldık.
- **"Bunun önbellek çakışması olmadığını nereden biliyorsunuz?"** Tur C'de prefetcher'sız önbellek modelinde her q'da kaçırma sayısı aynı çıktı.
- **"Neden root ile kapatmadınız?"** Bit yalnızca M-mode'da yazılabiliyor; root S-mode'da kalıyor.
- **"Yazılım prefetch neden q=7'de çalışmıyor?"** Henüz bilmiyoruz; mesafe taraması gelecek iş.
- **"Büyük sayfa denediniz mi?"** Kernel'de THP desteği yok.
- **"Ön okuma neden her qubit'te açık değil?"** İyi qubitlerde %29 yavaşlatıyor; yalnızca q=7–8'de kârlı.
- **"Bu prefetcher fikri yeni mi?"** Tamamen değil; VLDP, SPP, Best-Offset benzer desenleri öğreniyor. Katkımız X60'ın bu deseni kaçırdığını ölçüp nedenini göstermek ve kaybın geri alınabildiğini kanıtlamak.
- **"Blocking zaten çözüyorsa prefetcher'a neden gerek var?"** Blocking kodu yeniden düzenlemeyi gerektiriyor ve %20–33 kayıp bırakıyor. Donanım düzeltmesi bütün programlara kod değişmeden yarar.
- **"Ön okuma gerçek devrede neden sadece %4?"** Grover'da adımların yalnızca %9'u q=7–8'i hedefliyor; kazanç küçük ama 5 yeni süreçte de tutarlı.
- **"8 thread'de neden ön okuma işe yaramıyor?"** Bant genişliği dolu; ön okuma ek trafik oluyor.
