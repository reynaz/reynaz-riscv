# gem5 — hocaya anlatılacak noktalar (toplantı notu)

**Geçen toplantıdaki soru:** "gem5 ile L2 durumunu ve miss'lerin süreyi nasıl etkilediğini anla."

**Kurulum (1 cümle):** gem5 26.0, RiscvMinorCPU (in-order) 1.8 GHz, L1D 32 KiB, L2 512 KiB, n = 20 (8 MiB vektör), q = 0–11, 8 farklı L1/L2 prefetcher ayarı (none, stride, next-line, BOP, SPP, AMPM). Toplam 80 simülasyon.

## Ana bulgular
1. **gem5 board'daki q=7–8 tepesini üretmiyor.** Board q=7'de +114%, q=8'de +78% yavaşlıyor; gem5'in 8 ayarının hiçbiri q=7'de +14%'ü geçmiyor (çoğu +3%'ün altında).  → Figür (a)
2. **Tersine, gem5'in stride prefetcher'ları q=4'te çöküyor** (+66% / +80%), board ise q=4'te sadece +1.3%. Yani gem5'in prefetcher'ı ile X60'ın donanım prefetcher'ı farklı davranıyor; tepe noktası prefetcher'ın hangi stride'ı kaçırdığına bağlı.
3. **Mekanizma: miss SAYISI değil, miss'in NEREDEN servis edildiği belirleyici.** none+stride ayarında L1D miss sayısı her q'da aynı (~131 bin = vektördeki line sayısı). q=4'te bu miss'lerin %100'ü DRAM'e gidiyor (+66%); diğer q'larda %92–98'i L2'den (prefetch edilmiş) geliyor (≤ +5%).  → Figür (b)
4. **Board ile tutarlı:** board'da da yavaşlamanın arttığı q=5–8'de "prefetch edilmeyen line" oranı %26–40'a çıkıyor, q≤4 ve q≥11'de ~%0. Aynı hikâye: prefetcher stride'ı yakalayamayınca miss'ler DRAM'e düşüyor.
5. **DRAM trafiği her ayarda aynı** (~8.39 MB okuma + 8.39 MB yazma = vektörün bir katı) → yavaşlama ek veri hareketinden değil, gecikmenin gizlenememesinden.

## Dürüstçe söylenecek sınırlamalar
- gem5 **kalibre değil**: L2 ~15 vs board ~34 cycle, DRAM 66 vs ~172 ns, DDR4 vs LPDDR4X. Bu yüzden mutlak süre değil, **q=0'a göre yavaşlama (%)** karşılaştırılıyor. (q=0'da ns/pair yine de yakın: gem5 ~18.7, board 18.85.)
- Board ölçümü n=24, gem5 n=20 (gem5 n=24'te çok yavaş). Aynı q'da stride aynı; ikisi de L2'den çok büyük.
- gem5'te X60'ın gerçek prefetcher'ı yok; 8 ayar "hangi prefetcher davranışı bu deseni üretir" sorusunun taraması.

## Hocaya sorulabilecek / sonraki adım
- gem5 gecikmelerini board'a kalibre edip (L2 34 cycle, DRAM ~170 ns) yeniden koşmak mı, yoksa gem5'i "mekanizma kanıtı" olarak bırakıp nicel kısmı PMU + lat_chase ile mi anlatmak? (Önerim: ikincisi; paper'da gem5 = nitel mekanizma.)
