# X60 prefetcher'ını açıp kapatma (diğer hoca için, root gerekli)

## Kısa cevap: "root yetkisi yeter mi?"

**Hayır, tek başına yetmez.** Root olmak gerekli ama yeterli değil.

- Prefetcher'ın açma/kapama biti, SpacemiT'e özel **MSETUP CSR'ının (adres 0x7c0) 5. biti (PFE, "prefetch functionality enable")**.
  - Kaynak 1: upstream OpenSBI, `platform/generic/include/spacemit/common.h`: `#define CSR_MSETUP 0x7c0`, `/* prefetch functionality enable */ #define MSETUP_PFE _BITUL(5)`. K1 açılışta `csr_set(CSR_MSETUP, DE|IE|BPE|PFE|MME|ECCE)` yapıyor.
  - Kaynak 2: SpacemiT'in kendi OpenSBI'ı (`k1-bl-v2.2.y`), `cacheflush.h`: `csi_enable_dcache()` → `csr_set(CSR_MSETUP, 0x10073)`, `csi_disable_data_preftch()` → `csr_clear(CSR_MSETUP, 32)`. Yani bit 5 = **veri** prefetcher'ı.
  - Kaynak 3: SpacemiT U-Boot `arch/riscv/cpu/x60/cache.c`: yorum satırı aynen **"csr:0x7c0 can be accessed in MMODE only"**.
- RISC-V'de 0x7c0–0x7ff aralığı **M-mode** (makine modu) özel CSR'ları. Linux çekirdeği, root dahil, **S-mode**'da çalışır. Çekirdekten `csrw 0x7c0` denenirse "illegal instruction" ile çöker. M-mode'da çalışan tek yazılım OpenSBI (ve açılıştaki U-Boot SPL).
- Bu yüzden iki parça gerekiyor: (1) OpenSBI'a küçük bir ek (bir SBI çağrısı), (2) bu çağrıyı yapan küçük bir Linux çekirdek modülü. İkisi de root ister; (1) bir kere firmware yazıp yeniden başlatmayı gerektirir.
- Not: bit isimleri SpacemiT'in yayımlanmış bir belgesinden değil, açık kaynak firmware'den çıkarım (rustsbi `spacemit-riscv` crate'i de böyle not düşüyor). PFE'nin L2 prefetcher'ını da kapatıp kapatmadığı bilinmiyor; Tur E'deki "pfoff" koşusu bunu ölçerek gösterecek.

## Dosyalar

| dosya | ne |
|---|---|
| `x60pf_opensbi.patch` | SpacemiT OpenSBI (`k1-bl-v2.2.y`) için yama: vendor SBI uzantısı EID `0x09000000 + mvendorid` (K1: `0x09000710`). FID 0 = MSETUP'ı oku, FID 1 = PFE'yi kapat (a0=0) / aç (a0=1). Sadece çağıran çekirdeği etkiler. Varsayılan davranışı değiştirmez: çağrılmadıkça prefetcher açık kalır. |
| `fw_dynamic_x60pf.itb` | Yamalı, derlenmiş OpenSBI (commit `fe3b1fbb`, `k1_defconfig`). Burada derlendi; kartta denenmedi. |
| `x60pf_mod/` | Çekirdek modülü (`x60pf.c`, `Makefile`). `/proc/x60_pf` dosyası açar. Linux 6.6'ya karşı derleme testi geçti. |

## Adımlar (karta root erişimi olan kişi yapar)

**Uyarı:** Firmware bölümüne yanlış dosya yazmak kartı açılmaz hale getirebilir. Kart okulun ve paylaşımlı. Mümkünse bu işi **ayrı bir SD kartta** (Orange Pi RV2 imajı yazılmış) yapın; olmuyorsa önce yedek alın.

### 1) Kartın firmware düzenini öğren (hiçbir şey değiştirmez)
```
dmesg | grep -i -E "sbi|opensbi" | head
ls -l /dev/disk/by-partlabel/
cat /proc/mtd            # SPI NOR flash'tan açılıyorsa firmware burada olabilir
lsblk
```
SpacemiT'in standart imajlarında bölümler `bootinfo, fsbl, env, opensbi, uboot, bootfs, rootfs` adlarını taşır. **`opensbi` adlı bir bölüm (ya da `/proc/mtd`'de opensbi bölümü) görünmüyorsa dur**; çıktıyı bize gönderin, yazılacak yeri ona göre belirleriz.

### 2) Yedek al
```
sudo dd if=/dev/disk/by-partlabel/opensbi of=~/opensbi_yedek.img bs=1M
```

### 3) Yamalı OpenSBI'ı yaz ve yeniden başlat
Hazır dosyayla:
```
sudo dd if=fw_dynamic_x60pf.itb of=/dev/disk/by-partlabel/opensbi conv=fsync
sudo reboot
```
Ya da kendin derle (x86 makinede çapraz derleme, ~10 sn):
```
git clone -b k1-bl-v2.2.y https://github.com/spacemit-com/opensbi && cd opensbi
git apply ../x60pf_opensbi.patch
make CROSS_COMPILE=riscv64-linux-gnu- PLATFORM=generic PLATFORM_DEFCONFIG=k1_defconfig
# -> build/platform/generic/firmware/fw_dynamic.itb   (mkimage için u-boot-tools gerekli)
```

### 4) Modülü derle ve yükle (kartta)
```
sudo apt install linux-headers-$(uname -r)     # yoksa Orange Pi'nin header paketi
cd x60pf_mod && make
sudo insmod x60pf.ko
cat /proc/x60_pf          # her CPU: msetup=0x... prefetch=ACIK
```
`insmod` "OpenSBI'de ... uzantısı yok" derse, 3. adımdaki firmware yüklenmemiş demektir.

### 5) Ölçüm
```
sudo chmod 666 /proc/x60_pf      # öğrencinin sudo'suz kullanabilmesi için (yeniden başlatınca geri döner)
echo 0 > /proc/x60_pf            # tüm CPU'larda prefetcher KAPALI
echo 1 > /proc/x60_pf            # tekrar AÇIK
echo "0 3" > /proc/x60_pf        # sadece CPU 3'te kapalı
```
`run_round_e.sh` `/proc/x60_pf` yazılabilir görürse "prefetcher kapalı" koşusunu kendisi yapar ve sonunda tekrar açar.

Not: Çekirdek derin uyku (cpuidle) durumundan dönerken firmware `csi_enable_dcache()` ile PFE'yi tekrar açıyor olabilir. Script ölçüm sonunda durumu tekrar okuyup kaydediyor (`x60pf_after_pfoff_*.txt`). KAPALI kalmadıysa ölçüm sırasında derin uykuyu kapatın:
```
for s in /sys/devices/system/cpu/cpu*/cpuidle/state[1-9]*/disable; do echo 1 | sudo tee $s; done
```

### 6) Geri alma
```
sudo rmmod x60pf                         # prefetcher tüm CPU'larda tekrar açılır
sudo dd if=~/opensbi_yedek.img of=/dev/disk/by-partlabel/opensbi conv=fsync   # orijinal firmware
```
Yamalı firmware'i bırakmanın zararı yok: modül yüklenmediği sürece kart eskisi gibi davranır.
