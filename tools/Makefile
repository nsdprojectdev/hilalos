CC = gcc
CFLAGS = -O2 -Wall -Wextra

all: mkpayload mkpe32 mkhlp mkfs_hfs

mkpayload: mkpayload.c
	$(CC) $(CFLAGS) -o mkpayload mkpayload.c

mkpe32: mkpe32.c
	$(CC) $(CFLAGS) -o mkpe32 mkpe32.c

mkhlp: mkhlp.c
	$(CC) $(CFLAGS) -o mkhlp mkhlp.c

mkfs_hfs: mkfs_hfs.c ../include/hfs.h
	$(CC) $(CFLAGS) -o mkfs_hfs mkfs_hfs.c

clean:
	rm -f mkpayload mkpe32 mkhlp mkfs_hfs
