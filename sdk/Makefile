CC      = x86_64-linux-gnu-gcc
CFLAGS  = -ffreestanding -nostdlib -nostdinc -fno-pic -fno-stack-protector \
          -mno-red-zone -mno-sse -mno-mmx -mno-80387 \
          -fno-asynchronous-unwind-tables -Os -Wall -Werror \
          -I../libc/include -I../include
LDFLAGS = -nostdlib -static -no-pie -Wl,-T,link.ld -Wl,--build-id=none
BUILD   = ../build/sdk
LIBC    = ../build/libc/libc.a

APPS = libctest.elf fstest.elf devtest.elf mmtest.elf ipctest.elf pkgdemo.elf forktest.elf editor.elf keylog.elf shatest.elf aestest.elf rsatest.elf httpget.elf x509test.elf httpsget.elf

all: $(addprefix $(BUILD)/,$(APPS))

$(BUILD):
	mkdir -p $@

$(LIBC):
	$(MAKE) -C ../libc

$(BUILD)/%.elf: apps/%.c $(LIBC) link.ld $(wildcard ../libc/include/*.h) $(wildcard ../include/*.h) | $(BUILD)
	$(CC) $(CFLAGS) $(LDFLAGS) $< $(LIBC) -o $@
	@x86_64-linux-gnu-readelf -h $@ | grep -E "Type|Entry"

clean:
	rm -rf $(BUILD)
