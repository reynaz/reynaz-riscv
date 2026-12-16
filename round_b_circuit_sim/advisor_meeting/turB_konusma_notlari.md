# Tur B – Hocaya konuşma notları (n=20, AoS)

**Kurulum:** circsim (C + OpenMP), SpacemiT K1 (X60), 1.6 GHz performance governor. Devreler: QFT (240 kapı), rastgele (300), Grover (590). Varyantlar: baseline, blocking B13 (64 KB blok) ve B14 (128 KB), statik qubit remapping (R), B13+R. Doğruluk referanslara karşı 300/300. Süreler medyan, tekrarlar arası fark ≤%0.4.

1. **Blocking her yerde kazandırıyor ve kazanç thread sayısıyla büyüyor.** 1 thread'de 1.13–1.18×, 8 thread'de 1.49–1.69×. B13 ile B14 arasında anlamlı fark yok.
2. **Neden thread ile büyüyor:** baseline 8 thread'de DRAM bant genişliğine takılıyor (1t→8t ölçekleme QFT 5.0×, Random 3.9×, Grover 4.2×). Blocking ile aynı ölçekleme 5.5–6.8×. Yani blocking, bellek trafiğini azaltarak paralel ölçeklemeyi açıyor. (Grafik: turB_thread_olcekleme)
3. **Grover en az kazanan devre:** B13'te 238 adımın 207'si hâlâ tam state-vector geçişi (QFT'de 30 adımın 21'i, rastgelede 118'in 70'i ama bu adımlar çok daha az kapı birleştiriyor). Grover'ın çok-kontrollü/difüzyon kapıları bloğa sığmıyor.
4. **Remapping (R) tek başına tutarlı bir etki göstermiyor:** 0.91× ile 1.13× arası, yönü konfigürasyona göre değişiyor; B13+R de B13'ten hep biraz yavaş. Sebep: bu devrelerde kapılar qubitlere dengeli dağılıyor, "yavaş" pozisyonlardaki (5–8) qubitleri taşımak toplam trafiği değiştirmiyor.
5. **Sıradaki adım:** remapping'in etkisini göstermek için kapı kullanımı dengesiz bir devre (QPE) ve n=22/24 ile SoA ölçümleri.

**Henüz olmayanlar (dürüstçe söyle):** sonuç klasöründe yalnızca n=20 AoS var; n=22, n=24 ve SoA koşuları yok. 8 thread'de sadece spread ölçüldü.
