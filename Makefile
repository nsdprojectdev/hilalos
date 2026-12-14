ASM        = nasm
CC         = x86_64-linux-gnu-gcc
LD         = x86_64-w64-mingw32-ld.bfd
ASMFLAGS64 = -f win64
CFLAGS     = -ffreestanding -mno-red-zone -m64 -O2
LDFLAGS    = -nostdlib -e EfiMain --subsystem 10

.PHONY: all tools kernel boot libc sdk image clean

all: tools kernel boot

tools:
	$(MAKE) -C tools

kernel:
	$(MAKE) -C kernel

boot:
	$(MAKE) -C boot

libc:
	$(MAKE) -C libc

sdk: libc
	$(MAKE) -C sdk

image: all
	./tools/mkimg.sh hilalos.img

bios_image: kernel
	./boot/mkimg_bios.sh hilalos_bios.img

clean:
	$(MAKE) -C tools clean
	$(MAKE) -C kernel clean
	$(MAKE) -C boot clean
	rm -f hilalos.img hilalos_bios.img *.img
