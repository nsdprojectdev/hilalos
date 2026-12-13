# HilalOS — Netboot İmaj Kronolojisi

Derleme: 2026-10-18 · Kaynak: nsd1 (nb) `tftp.log`, `build/*.hbo`, `boot/*.img`, `hilal_backups/`, `PLAN.md`, oturum kayıtları

Bu belge, HilalOS'un ilk geliştirilmesinden bugüne üretilen **netboot/kernel imajlarını tarih sırasıyla** ve **hangi sonuçların alındığını** listeler.

---

## Eylül 2026 — Netboot'un Doğuşu ve İlk İmajlar

| Tarih | İmaj / Çalışma | Sonuç |
|---|---|---|
| 21 Eyl | (imaj yok) e1000 bus-master fix + IP/ICMP/UDP/TFTP yığını QEMU'da uçtan uca doğrulandı; `tftp` ile HBO indirme; grafik menü + in-kernel HBO loader; local chainboot 2. kernel'e kadar kanıtlandı | İlk netboot kanıtı. Not: chainboot sonrası sessizlik/scheduler bozulması (tek örnek) — açık konu olarak kaydedildi |
| 24-25 Eyl | `hilalos_p50.img` (24 Eyl 23:27), `hilalos_p52.img` (23:56), `hilalos_p53.img` (25 Eyl 00:16), `hilalos_p53kbd.img` (00:32) — `hilal_backups/` | USB'ye yazıldı + provenance tam. p52: EBDA clobber kök neden (LBA318-320 kopyaları 0x9FC00'ü eziyor; HBO hedefi 0x80000→0x40000). p53: "donma" = görünmez CLI (VGA text yok) → vgatext mirror fix + stale-link dersi |
| 27 Eyl 18:51 | `rescue_kernel.hbo` (144036 B) + `rescue_usb.img` | QEMU |
| 28 Eyl 08:19 | `hang_kernel.hbo` (116356 B) | Donma teşhisi amaçlı varyant |
| 28 Eyl 09:04 | `autoshot_kernel.hbo` (123060 B) + `autoshot.img` (09:05) | QEMU |
| 28 Eyl 09:57 | `autogui_kernel.hbo` (125076 B) + `autogui.img` (09:58) | TFTP ile tam indirildi (tftp.log: 245 blok) |
| 28 Eyl 11:33 | `noreap_kernel.hbo` (124884 B) + `noreap_usb.img` | TFTP ile tam indirildi (244 blok) |
| 28 Eyl 13:43 | `directnet_kernel.hbo` (119572 B) | QEMU |
| 28 Eyl 23:52 | `installer_kernel.hbo` (125620 B) + `installer_usb.img` | TFTP ile tam indirildi (246 blok) |
| 29 Eyl 02:17 | `normal_kernel.hbo` (144788 B), `skipmenu_kernel.hbo` (144820 B) + `skipmenu.img` (02:18) | QEMU |
| 3 Eki 21:32 | `hilalos_bios.img` | Ara dönem imajı |

**TFTP kanıtı:** `tftp.log`'daki tamamlanan indirmeler 244/245/246 blok boyutlarıyla noreap/autogui/installer ile birebir eşleşiyor.

---

## Ekim 2026 — Gerçek TP Netboot Kampanyası

| Tarih | İmaj / Çalışma | Sonuç |
|---|---|---|
| 17 Eki 01:47 | `rescue_shell.img` | Kampanya başlangıcı |
| 17 Eki 11:25-15:17 | `stage1_v2/v3` + `stage2_v2/v3` asm; build4-14 + edit3-15; usbwrite#1-5 (13:33-15:10) | USB/netboot zincir altyapısı (v1-v3); QEMU testleri (monitor5-11, cap15-17) |
| 17 Eki 23:59 → 18 Eki 01:20 | build15-18b + edit16-19b; usbwrite#6-8; run15/16 | v4-v6 dilimi |
| 18 Eki 00:51 | `directnet_usb.img` | USB imajı |
| 18 Eki ~01:00-01:36 | v7 (~build17/18), 146112 B → TP HDD'ye HEAL | TP'de HDD kurulumu çalıştı; netboot testi 01:36 "fail block 2"; K9 sonrası donma |
| 18 Eki 02:06-02:29 | **v8** build19/edit20, 146436 B (md5 `b0bd9db189e2f8da9ed148e9438f38e0`) + usbwrite#9; pmm bit_table + TFTP sabır düzeltmeleri | QEMU diag9 E2E OK. TP 02:29: zincir boot çalıştı ama RRQ sunucuya ulaşmadı (kök neden: arp.c'deki SLIRP MAC `52:55:0A:00:02:02` fallback'i — gerçek HW'da ilk kez patladı) + ~0.7 sn'de donma |
| 18 Eki 02:49-03:13 | **v9** edit21/build20, 146468 B (md5 `0e07a9646c59501e2fa3ab2a2c5c12aa`) + usbwrite#10; broadcast ARP fallback + klavye kontrolü kaldırma | QEMU diag10 E2E OK. **TP 03:13: RRQ ulaştı, blok 1→34 indi** → 34→35'te ~0.7 sn'de donma ("fail block 35") — gerçek HW netboot'ta en ileri nokta |

---

## Kanıt / İstatistik

- `tftp.log` (4996 satır): 87 RRQ (46× `10.0.2.15`, 41× `10.0.2.1`); tamamlanan indirmeler:
  - `290×1 + 291×8 + 292×6 + 299×6` → erken dönem ~148-153 KB çekirdekler (bugünkü arşivde dosya eşleşmesi yok)
  - `244 + 245×7 + 246×6` → Eylül teşhis ailesi (noreap/autogui/installer)
  - `286×1` → v7 (146112 B); `287×9` → v8/v9 (146436/146468 B)
  - ~827 sunucu başlatma izi (tekrarlı/otomatik restart) + eski bind hatası gürültüsü
- Tarihsel ders: `52:55:0A:00:02:02` SLIRP MAC fallback'i 21 Eylül'den beri `arp.c`'deydi (PLAN.md'de bilinçli QEMU çözümü olarak yazılı) — yalnızca gerçek TP'de (v8) sorun oldu; v9'da broadcast fallback ile düzeltildi.
- 18 Eki 16:42: nb yeniden başladı; sunucu otomatik ayağa kalktı (pid 1527, `0.0.0.0:69`). `/tmp` silindi → `diag10.img`, `qz*.log`, `usbwrite9/10.sh` kayboldu (imajlar USB'de; scriptler yerel `/tmp/opencode/`'da).

## Dosya Konumları

- Kernel imajları: `/home/nsd/hilal_os/build/*.hbo` (tarihli arşiv) + güncel `kernel.hbo`
- USB/HDD imajları: `/home/nsd/hilal_os/boot/*.img`, `/home/nsd/hilal_backups/hilalos_p50..p53kbd.img`
- Sunucu: `/home/nsd/hilal_tools/tftp_fast.py`, log `/home/nsd/tftp.log`
- Yerel kampanya scriptleri: `/tmp/opencode/build4-20.sh`, `edit3-21.py`, `usbwrite.sh..usbwrite8.sh`, `srv9/10.sh`
- Kaynaklar: `/home/nsd/hilal_os/PLAN.md`, `/home/nsd/hilal_os/docs/`, `/root/hilal_work/RESUME.md`
