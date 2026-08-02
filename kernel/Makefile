CC       = x86_64-linux-gnu-gcc
CFLAGS   = -ffreestanding -nostdlib -fno-stack-protector -mno-red-zone \
           -fno-PIC -O2 -Wall -Werror -I../include -mno-sse -mno-mmx -mno-80387 \
           -DDEBUG -DMINIMAL
LD       = x86_64-linux-gnu-ld
BUILD    = ../build

VPATH    = .:../drivers:../fs:../gui

all: $(BUILD)/kernel.bin $(BUILD)/kernel.hbo

$(BUILD):
	mkdir -p $@

OBJS = \
	entry.o cli.o pmm.o idt.o isr.o isr_preempt.o pic.o \
	paging.o kmalloc.o task.o panic.o gdt.o elf.o \
	driver.o security.o resource.o service.o \
	ata.o keyboard.o \
	fat32.o romfs.o vfs.o part.o trace.o

BUILT_OBJS = $(addprefix $(BUILD)/, $(OBJS))

$(BUILD)/%.o: %.c | $(BUILD)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD)/%.o: %.S | $(BUILD)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD)/panic.o: CFLAGS += -Wno-unused-variable -Wno-unused-function

$(BUILD)/kernel.bin $(BUILD)/kernel.elf: $(BUILT_OBJS) link.ld link_elf.ld
	$(LD) -T link.ld -nostdlib $(BUILT_OBJS) -o $(BUILD)/kernel.bin
	x86_64-linux-gnu-ld -T link_elf.ld -nostdlib $(BUILT_OBJS) -o $(BUILD)/kernel.elf 2>/dev/null

$(BUILD)/kernel.hbo: $(BUILD)/kernel.bin $(BUILD)/kernel.elf
	../tools/mkpayload $(BUILD)/kernel.bin $(BUILD)/kernel.hbo 0 $$(x86_64-linux-gnu-size $(BUILD)/kernel.elf | awk 'END{print $$3}')

clean:
	rm -rf $(BUILD)
