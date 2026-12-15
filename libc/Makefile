CC      = x86_64-linux-gnu-gcc
AR      = x86_64-linux-gnu-ar
CFLAGS  = -ffreestanding -nostdlib -nostdinc -fno-pic -fno-stack-protector \
          -mno-red-zone -mno-sse -mno-mmx -mno-80387 -fno-asynchronous-unwind-tables -Os -Wall -Werror \
          -Iinclude -I../include
BUILD   = ../build/libc

CSRC = syscall.c ipc.c string.c stdlib.c stdio.c sha256.c aes.c hmac.c rsa.c x509.c tls.c
OBJS = $(addprefix $(BUILD)/,$(CSRC:.c=.o)) $(BUILD)/crt0.o

all: $(BUILD)/libc.a

$(BUILD):
	mkdir -p $@

$(BUILD)/%.o: %.c $(wildcard ../include/*.h) $(wildcard include/*.h) | $(BUILD)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD)/%.o: %.S $(wildcard ../include/*.h) $(wildcard include/*.h) | $(BUILD)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD)/libc.a: $(OBJS)
	$(AR) rcs $@ $(OBJS)
	@echo "libc: $@"

clean:
	rm -rf $(BUILD)
