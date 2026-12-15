# HilalOS — Mimari Selamlaşma Yüzeyi ve RISC-V Port Planı (HAL v1)

> Amaç: x86-64'e kilitli olmayan parçaları ayırmak ve RISC-V
> backend'inin neyi yeniden yazması gerektiğini netleştirmek.
> Her şey kendi tasarımımız/kodumuzla yazılır; dış kaynaklar
> yalnızca spesifikasyon/davranış için okunur (özgünlük ilkesi).

## 1. Taşınabilir taraf (değişmeden gider)

| Bileşen | Not |
|---|---|
| `libc/` (string, stdio, stdlib, sha256, ipc istemcisi) | Saf C; sadece `crt0.S` x86 asm — RISC-V crt0 gerekir |
| `fs/` (vfs.c, hfs.c mantığı, fat32.c mantığı) | Blok aygıtı arayüzü `ata_read_sectors/ata_write_sectors` üzerinden; backend aynı imzayı virtio-blk ile sağlar |
| `kernel/net/*` (eth/IP/UDP/TCP/DNS/TFTP) | NIC sürücüsü hariç taşınabilir |
| `kernel/task.c` zamanlayıcı mantığı, `kernel/ipc.c`, `kernel/pkg.c`, `kernel/security.c` | C mantığı; asm bağımlılığı yok |
| `sdk/apps/*` (forktest, ipctest, editor, shatest...) | `exec3` ELF ABI aynı kalırsa aynen çalışır |
| Disk düzeni (HBO slotu, boot sayacı+stamp, FAT32, HFS) | Sektör bazlı; her blok aygıtında aynı |

## 2. `include/arch.h` sözleşmesi (HAL v1)

Yeni/tanınan her mimari ilkel şu başlıktan gelir; kod ham asm
yerine bunları çağırır. x86 karşılıkları bugün inline asm'dir:

- `arch_cli/sti/hlt/cli_hlt/sti_hlt/pause` — kesme ve bekleme
- `arch_inb/arch_outb` — x86 port IO (RISC-V'de MMIO penceresi)
- `arch_wmb/arch_rmb` — bellek bariyerleri

Dönüşüm durumu: C tarafındaki tüm pause/cli/sti/hlt noktaları
(47 adet) arch.h üzerinden geçiyor. Sürücü içlerindeki ham
`inb/outb` bilinçli olarak bırakıldı — sürücüler zaten donanıma
özgü katman (bkz. §3); yeni yazılan sürücü/portable kod arch.h
kullanır.

## 3. x86'ya kilitli parçalar (RISC-V backend'inin yeniden yazacakları)

| Dosya | Neden kilitli | RISC-V karşılığı |
|---|---|---|
| `boot/stage1.asm`, `boot/stage2.asm`, `boot/hbo_stub.S` | Gerçek mod + HDD/PXE MBR zinciri | Yok — OpenSBI firmware yükleyicisi; kernel payload @0x80200000 |
| `kernel/entry.c` (başlangıç) | x86 boot varsayımları, bit tablosu | RISC-V giriş: hartid/DTB ayrıştırma, stack kurulumu |
| `kernel/idt.c`, `kernel/gdt.c`, `kernel/isr.c` trap yolları, `kernel/isr_preempt.S`, `kernel/ring3.S`, `kernel/ap_tramp.S` | IDT/GDT, iretq frame, trampoline | stvec trap vector, sscratch, context-switch asm, satp, ecall syscall girişi |
| `kernel/paging.c` | 4 seviyeli x86 paging + 2MB identity | Sv39 (3 seviye) + linear map |
| `kernel/apic.c`, `kernel/pic.c`, `kernel/smp.c` (APIC kısmı) | LAPIC/IOAPIC/INIT-SIPI | CLINT (timer+IPI) + PLIC; hart bring-up SBI HSM ile |
| `drivers/keyboard.c`, `drivers/mouse.c`, `kernel/vgatext.c` | PS/2 + VGA metin modu | virt UART (16550 MMIO) + (opsiyonel) virtio-gpu/framebuffer |
| `drivers/usb.c`, `ehci.c` | UHCI/EHCI x86 çevre birimi | virtio-input (opsiyonel, sonraya) |
| `drivers/ata.c`, `ahci.c`, `nvme.c` | x86 depolama denetleyicileri | virtio-blk-mmio (aynı sektör API'si) |
| `drivers/nic.c` (e1000e) | e1000e donanımı | virtio-net-mmio (aynı eth API'si) |
| `libc/crt0.S`, syscall asm | x86 `int 0x80` | ecall tabanlı crt0 + sc1/2/3 |
| `kernel/acpi.c` | ACPI (x86/UEFI platformu) | SBI SRST ile poweroff/reset |

## 4. RISC-V backend planı (QEMU `virt` + OpenSBI)

Sıralama — her adım QEMU'da doğrulanmadan sonrakine geçilmez:

1. **M0 — HAL v1 (bu adım):** arch.h sözleşmesi + çağrı
   noktalarının dönüşümü + bu doküman. x86 davranışı aynı.
2. **M1 — Boot into shell:** OpenSBI payload olarak boot,
   UART16550 üzerinde `hilal>` promptu (readline + temel
   komutlar: tick/whoami/ls). Trap vector + CLINT timer tick.
3. **M2 — Bellek + FS:** Sv39 paging, PMM (DTB bellek haritası),
   virtio-blk, HFS mount, `ls/cat`, HEAL/installer uyarlaması
   (aynı LBA düzeni; stamp kavramı aynen).
4. **M3 — Userland:** ecall syscall'lar, exec3 ELF (RISC-V ELF),
   forktest/ipctest/shatest/port testleri. libc crt0 portu.
5. **M4 — SMP:** CLINT IPI / SBI HSM ile hart bring-up;
   schedulerın per-CPU modeli aynen (bu yüzden x86'da önce
   SMP scheduler yapıldı).
6. **M5 — Sürücüler/görevler:** virtio-net (ağ testleri),
   editör (framebuffer varsa), paket yöneticisi doğrulaması.

Tahmin: M1 birkaç hafta yoğun çalışma; M2–M3 aylar. Ön şart
(yerine getirildi): x86'da SMP scheduler + installer + fork
modeli oturmuş olsun — mimari donmadan port başlamaz.

## 5. Bilinen x86 artıkları (port sırasında ilk temizlenecekler)

- `smp.c` içindeki MADT/ACPI taraması (x86-spesifik keşif)
- `vgatext.c` ve `fbcon.c` içindeki VGA/LFB varsayımları
  (fbcon zaten "ekran var" modelinde; RISC-V'de ya yok ya
  virtio-gpu framebuffer)
- `isr.c` içindeki panic dump yollarına gömülü x86 register'ları
- Sürpriz: `__atomic_*` kullanımları taşınabilir C11 atomikleri —
  spinlock'lar aynen çalışır; `pmm`/`kmalloc` kilitleri de öyle.
