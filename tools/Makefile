CC = gcc
CFLAGS = -O2 -Wall -Wextra

all: mkpayload mkpe32

mkpayload: mkpayload.c
	$(CC) $(CFLAGS) -o mkpayload mkpayload.c

mkpe32: mkpe32.c
	$(CC) $(CFLAGS) -o mkpe32 mkpe32.c

clean:
	rm -f mkpayload mkpe32
