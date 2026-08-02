NASM       = nasm
CC         = x86_64-w64-mingw32-gcc-posix
LD         = x86_64-w64-mingw32-ld.bfd
NASMFLAGS  = -f win64
CFLAGS     = -ffreestanding -mno-red-zone -m64 -O2 -Wall -Werror
LDFLAGS    = -nostdlib -e EfiMain --subsystem 10

all: BOOTX64.EFI

boot_pe.o: boot_pe.asm
	$(NASM) $(NASMFLAGS) -o $@ $<

load_kernel.o: load_kernel.c
	$(CC) $(CFLAGS) -c -o $@ $<

BOOTX64.EFI: boot_pe.o load_kernel.o
	$(LD) $(LDFLAGS) -o $@ $^

clean:
	rm -f boot_pe.o load_kernel.o BOOTX64.EFI
