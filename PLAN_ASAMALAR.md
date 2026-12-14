# HILALOS YOL HARİTASI — AŞAMALAR (v1, 1 Aralık 2026)

Durum işaretleri: [x] tamam, [~] kısmen, [ ] bekliyor.

## Aşama 1: Temeli Sağlamlaştırma (Şu an → 2 hafta)
Yeni özellik yok; mevcut olanı "çökmeyecek" hale getirme.

1. [x] **kprintf format bug'ı** — MAC adresi yerine hex kod basılması
   (va_arg veya %s/%x hatası). Doğru log basımı hayati.
   → KÖK NEDEN (1 Ara): kodda printf/va_arg yok; `ser_hex()` 16 haneli
   sabit hex basıyordu, `nic` MAC'i bununla yazıyordu. `ser_mac()` eklendi
   (2 hane + ':'), GUI zaten doğruydu. TP'de doğrulandı:
   `MAC: <TP-MAC>`.
2. [x] **Ring3 #PF kilitlenmesi** — kullanıcı süreci çökünce kernel ayakta
   kalsın; görev ölsün, CLI'a temiz dönülsün. (1 Ara: `ring3 pf2` gerçek
   kullanıcı-modu #PF — 0x100000'e yazma → RIP=0x70000270 ERR=0x7
   CR2=0x100000 → UPF->K → CLI'a dönüş ✓; ABI testi de geçti. Not: ilk
   denemede tek seferlik takılma görüldü, üretilemedi — PMM/PTE şüphesi.)
3. [x] **HDD boot + HDD boot'ta NIC init** — NetBoot bağımlılığını azalt.
   HDD metin-modu kernel kuruldu; panik sonrası güç kesme testinde BIOS
   PXE DHCP'de bekleyip HDD'ye düştü → `chain_booted=0` + `qrdump` ile HDD
   kernel (156116 B) doğrulandı. Ağ (NIC init) aynı oturumda çalışıyor.
4. [x] **Fotoğraflanabilir panik ekranı** — Terminal Modern çerçeve +
   RIP/CR2/ERR/TICK/MSG + QR. Gerçek donanım testi: fotoğraf çekildi,
   QR `HILALOS E=0 R=0 C=0` olarak okundu (ekranla birebir). Güç kesme
   sonrası sistem HDD'den CLI'a döndü.

## Aşama 2: Donanım ve Sürücü Derinleşmesi (Ay 1-2)
Probe'dan gerçek sürücüye.

5. [~] **USB HID** — UHCI enum ÇÖZÜLDÜ (2 Ara): LS klavye tanındı
   (kbd addr=1, HID boot, intr polling). Kök neden: bu ICH'te FLBASE
   register'ı okunamıyor — frame list adresi `fl_page`'de tutuluyor.
   Kalan: kablosuz fare HS → **EHCI sürücüsü**; HID report/input testi.
6. [~] **AHCI / NVMe okuma-yazma** — port taraması var; gerçek SATA/NVMe
   diskten sektör oku/yaz + FAT32 entegrasyonu doğrulanacak.
7. [~] **HDA mixer** — codec keşfi var; verb sequence'ları bitecek
   (GUI bildirim sesleri; kritik değil).

## Aşama 3: Bellek ve Çekirdek Modernizasyonu (Ay 2-3)

8. [ ] **Higher-half kernel** — 0-4GB identity mapping bırakılacak;
   kernel sanal üst yarıya; sayfa 0 eşlenmeyecek (NULL deref koruması).
9. [~] **SMP** — APIC aktif; scheduler çok çekirdeğe taşınacak.
10. [ ] **VFS dosya izinleri** — FAT32'de izin yok; kendi VFS katmanında
    kullanıcı/root simülasyonu.

## Aşama 4: Kullanıcı Deneyimi ve Uygulama Ekosistemi (Ay 3-4)

11. [ ] **GUI'yi HDD/framebuffer yolunda doğrula** — PXE'de VBE yok;
    HDD boot'ta gerçek ekran kartı (VBE/FB) ile GUI testi.
12. [~] **ELF loader + exec** — loader var; diskten ELF okuyup Ring3
    süreç başlatma (`hilal > ./hesapmakinesi`).
13. [~] **GUI uygulamaları** — dosya yöneticisi, metin editörü vb.
    kendi syscall'larıyla (open/read/write/close) donatılacak.

## Aşama 5: Son Rötuşlar — "Kullanılabilir Masaüstü" (Ay 4-5)

14. [ ] **GUI kurulum sihirbazı** — installboot'un tıklanabilir hali.
15. [ ] **Kendi libc'si** — string/bellek/GUI yardımcıları standart
    kütüphane olacak (uygulama ekosistemi için).
16. [ ] **Güvenlik + kararlılık testleri** — soak, bellek sızıntısı,
    ağ kopma/yeniden bağlanma senaryoları.

## Aşama 6: HFS — Hilal File System (2 Ara 2026, tasarım PLAN.md'de)
Modern, kendi dosya sistemimiz; FAT32'nin yerini alacak (4KB blok, extent,
journal, CoW, CRC32C, hibrit klasör).

17. [ ] **HFS-1: mkfs.hfs (Format)** — süperblok + inode/block bitmap +
    inode tablosu + kök inode (2); `install` akışına entegrasyon.
18. [ ] **HFS-2: Salt-okur mount** — süperblok doğrula; Inode 2'den `ls`
    listeleme (henüz yazma yok).
19. [ ] **HFS-3: Yazma + Extents** — open/write; inode'a extent ekle, blok
    bitmap güncelle; 4'ten fazla extent için indirect/B-Tree.
20. [ ] **HFS-4: Journal + CoW** — değişiklikten önce journal kaydı; çökme
    sonrası replay; eski bloğu hemen silme.
21. [ ] **HFS-5: CRC32C checksum** — features biti; okurken doğrula, bozuksa
    "Dosya bozuk" uyarısı.

## Aşama 7: RISC-V Portu (GUI + SMP scheduler sonrası)

22. [ ] **HAL soyutlama + RISC-V (rv64) backend** — önce çekirdekte
    donanım soyutlama katmanı (paging/trap/context-switch/sürücü
    arayüzleri) çıkarılıp x86 ona bağlanır; sonra QEMU `virt` +
    OpenSBI hedefli port: boot (UEFI/SBI yükleme), Sv39 paging,
    trap/ecall syscall, CLINT/PLIC kesmeleri, 8250 MMIO seri,
    virtio-blk/net sürücüleri, SBI hart başlatma ile SMP.
    Taşınanlar: libc/SDK uygulamaları (yeniden derleme), HFS/VFS,
    IPC, güvenlik, `.hlp` paket formatı. Tahmin: boot eden QEMU
    portu birkaç hafta, kullanılabilir sistem aylar. Ön şart:
    Aşama 3.9 (SMP scheduler) ve Aşama 4.11 (GUI framebuffer)
    tamamlanmış olsun — mimari donmadan ikinci backend açılmaz.

---
Not: Her madde tamamlanınca bu dosyada [ ] → [x] yapılır ve
SEZON.md'ye kısa kanıt notu eklenir.
