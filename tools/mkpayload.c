#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>

#pragma pack(push, 1)
typedef struct {
    uint8_t  magic[4];      // "HBO\1"
    uint16_t version;       // 1
    uint16_t arch;          // architecture
    uint32_t flags;         // flags
    uint32_t entry_offset;  // offset to entry point
    uint32_t kernel_size;   // kernel size
    uint32_t bss_size;      // BSS size (zero-fill)
    uint32_t checksum;      // XOR checksum of payload
    uint64_t reserved;      // reserved
} hbo_header;
#pragma pack(pop)

int main(int argc, char **argv) {
    if (argc < 3 || argc > 5) {
        fprintf(stderr, "Usage: %s <input.bin> <output.hbo> [entry_offset] [bss_size]\n", argv[0]);
        return 1;
    }

    FILE *fin = fopen(argv[1], "rb");
    if (!fin) { perror("input"); return 1; }

    fseek(fin, 0, SEEK_END);
    long fsize = ftell(fin);
    fseek(fin, 0, SEEK_SET);

    uint8_t *data = malloc(fsize);
    if (!data) { fprintf(stderr, "malloc failed\n"); return 1; }
    fread(data, 1, fsize, fin);
    fclose(fin);

    uint32_t entry_off = (argc >= 4) ? strtoul(argv[3], NULL, 0) : 0;
    uint32_t bss_sz   = (argc >= 5) ? strtoul(argv[4], NULL, 0) : 0;

    uint32_t checksum = 0;
    for (long i = 0; i + 4 <= fsize; i += 4) {
        uint32_t word = *(uint32_t *)(data + i);
        checksum ^= word;
    }

    hbo_header hdr;
    memcpy(hdr.magic, "HBO\1", 4);
    hdr.version       = 1;
    hdr.arch          = 0;
    hdr.flags         = 0;
    hdr.entry_offset  = entry_off;
    hdr.kernel_size   = (uint32_t)fsize;
    hdr.bss_size      = bss_sz;
    hdr.checksum      = checksum;
    hdr.reserved      = 0;

    FILE *fout = fopen(argv[2], "wb");
    if (!fout) { perror("output"); return 1; }

    fwrite(&hdr, sizeof(hdr), 1, fout);
    fwrite(data, 1, fsize, fout);
    fclose(fout);

    printf("HBO v1 created: %s\n", argv[2]);
    printf("  Kernel size: %u bytes\n", (unsigned)fsize);
    printf("  Entry offset: 0x%X\n", entry_off);
    printf("  BSS size: %u bytes\n", bss_sz);
    printf("  Checksum: 0x%08X\n", checksum);
    printf("  Total file: %lu bytes\n", (unsigned long)(sizeof(hbo_header) + fsize));

    free(data);
    return 0;
}
