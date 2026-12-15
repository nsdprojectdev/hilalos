CC       = x86_64-linux-gnu-gcc
CFLAGS   = -ffreestanding -nostdlib -fstack-protector-strong -mno-red-zone \
           -fno-PIC -Os -Wall -Werror -ffunction-sections -fdata-sections -I../include -mno-sse -mno-mmx -mno-80387 \
           -fno-asynchronous-unwind-tables
CFLAGS += -DRESCUE_BOOT
LD       = x86_64-linux-gnu-ld
BUILD    = ../build

VPATH    = .:../drivers:../fs:../gui:net

all: $(BUILD)/kernel.bin $(BUILD)/kernel.hbo

$(BUILD):
	mkdir -p $@

OBJS = \
	entry.o cli.o vgatext.o pmm.o idt.o isr.o isr_preempt.o pic.o apic.o \
	paging.o kmalloc.o task.o panic.o qr.o gdt.o ring3.o elf.o mm.o \
	smp.o ap_tramp.o \
	driver.o security.o resource.o service.o \
	user_test.o \
	ata.o ahci.o keyboard.o mouse.o usb.o ehci.o nvme.o nic.o hda.o \
	fat32.o romfs.o vfs.o devfs.o part.o gui.o trace.o watchdog.o hfs.o acpi.o ipc.o pkg.o \
	ethernet.o arp.o ip.o icmp.o udp.o dns.o tftp.o tcp.o stack.o remote.o \
	bootmenu.o hbo_stub.o snap.o fbcon.o \
	install.o stage1_blob.o stage2_blob.o

BUILT_OBJS = $(addprefix $(BUILD)/, $(OBJS))

$(BUILD)/%.o: %.c $(wildcard ../include/*.h) | $(BUILD)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD)/%.o: %.S $(wildcard ../include/*.h) | $(BUILD)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD)/panic.o: CFLAGS += -Wno-unused-variable -Wno-unused-function
$(BUILD)/bootmenu.o: CFLAGS += -Wno-unused-function

$(BUILD)/stage1_blob.o: ../boot/stage1.asm | $(BUILD)
	nasm -f bin $< -o $(BUILD)/stage1.bin
	cd $(BUILD) && x86_64-linux-gnu-ld -r -b binary -o stage1_blob.o stage1.bin
	rm -f $(BUILD)/stage1.bin

$(BUILD)/stage2_blob.o: ../boot/stage2.asm | $(BUILD)
	nasm -f bin $< -o $(BUILD)/stage2.bin
	cd $(BUILD) && x86_64-linux-gnu-ld -r -b binary -o stage2_blob.o stage2.bin
	rm -f $(BUILD)/stage2.bin


$(BUILD)/kernel.bin $(BUILD)/kernel.elf: $(BUILT_OBJS) link.ld link_elf.ld
	x86_64-linux-gnu-ld -T link_elf.ld -nostdlib --gc-sections $(BUILT_OBJS) -o $(BUILD)/kernel.elf 2>/dev/null
	x86_64-linux-gnu-objcopy -O binary $(BUILD)/kernel.elf $(BUILD)/kernel.bin

$(BUILD)/kernel.hbo: $(BUILD)/kernel.bin $(BUILD)/kernel.elf
	../tools/mkpayload $(BUILD)/kernel.bin $(BUILD)/kernel.hbo 0 $$(x86_64-linux-gnu-size $(BUILD)/kernel.elf | awk 'END{print $$3}')

clean:
	rm -rf $(BUILD)
