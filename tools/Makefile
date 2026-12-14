CC = gcc
CFLAGS = -O2 -Wall -Wextra

all: mkpayload mkpe32 mkhlp

mkpayload: mkpayload.c
	$(CC) $(CFLAGS) -o mkpayload mkpayload.c

mkpe32: mkpe32.c
	$(CC) $(CFLAGS) -o mkpe32 mkpe32.c

mkhlp: mkhlp.c
	$(CC) $(CFLAGS) -o mkhlp mkhlp.c

clean:
	rm -f mkpayload mkpe32 mkhlp
