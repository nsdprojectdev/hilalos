/* mkhlp - build HilalOS .hlp package files.
 *
 * Usage: mkhlp <out.hlp> <pkgname> <version> <desc> <file[:mode]> ...
 *   <file>        host path; the entry name is its basename (<=16 chars)
 *   <file>:0755   explicit POSIX mode (octal); default 0755 for *.elf,
 *                 0644 otherwise
 *
 * Format must match include/hlp.h exactly. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

#define HLP_MAGIC       0x314C5048u
#define HLP_VERSION     1u
#define HLP_NAME_MAX    16
#define HLP_VER_MAX     8
#define HLP_DESC_MAX    48
#define HLP_MAX_FILES   8
#define HLP_MAX_PAYLOAD (256u * 1024u)

typedef struct __attribute__((packed)) {
    uint32_t magic, version, header_size, payload_size, payload_crc;
    uint32_t file_count;
    char name[HLP_NAME_MAX];
    char ver[HLP_VER_MAX];
    char desc[HLP_DESC_MAX];
} hlp_header_t;

typedef struct __attribute__((packed)) {
    char name[HLP_NAME_MAX];
    uint32_t size, mode, offset;
} hlp_entry_t;

_Static_assert(sizeof(hlp_header_t) == 96, "header size");
_Static_assert(sizeof(hlp_entry_t) == 28, "entry size");

static uint32_t crc32c(const uint8_t *d, uint32_t n) {
    uint32_t crc = 0xFFFFFFFFu;
    for (uint32_t i = 0; i < n; i++) {
        crc ^= d[i];
        for (int b = 0; b < 8; b++)
            crc = (crc >> 1) ^ (0x82F63B78u & (0u - (crc & 1u)));
    }
    return crc ^ 0xFFFFFFFFu;
}

static const char *base_name(const char *p) {
    const char *s = p;
    for (const char *q = p; *q; q++)
        if (*q == '/') s = q + 1;
    return s;
}

static int ends_elf(const char *p) {
    size_t n = strlen(p);
    return n >= 4 && strcmp(p + n - 4, ".elf") == 0;
}

static uint8_t payload[HLP_MAX_PAYLOAD];

int main(int argc, char **argv) {
    if (argc < 6) {
        fprintf(stderr,
                "usage: mkhlp <out.hlp> <name> <ver> <desc> <file[:mode]> ...\n");
        return 1;
    }
    const char *out = argv[1];
    int nfiles = argc - 5;
    if (nfiles > HLP_MAX_FILES) {
        fprintf(stderr, "mkhlp: too many files (max %d)\n", HLP_MAX_FILES);
        return 1;
    }
    if (strlen(argv[2]) > HLP_NAME_MAX || strlen(argv[3]) > HLP_VER_MAX ||
        strlen(argv[4]) > HLP_DESC_MAX) {
        fprintf(stderr, "mkhlp: name/ver/desc too long\n");
        return 1;
    }

    hlp_entry_t ents[HLP_MAX_FILES];
    memset(ents, 0, sizeof(ents));
    uint32_t off = (uint32_t)nfiles * sizeof(hlp_entry_t);

    for (int i = 0; i < nfiles; i++) {
        char spec[512];
        snprintf(spec, sizeof(spec), "%s", argv[5 + i]);
        uint32_t mode = 0;
        char *colon = strrchr(spec, ':');
        if (colon && colon[1]) {
            mode = (uint32_t)strtoul(colon + 1, NULL, 8);
            *colon = 0;
        }
        const char *bn = base_name(spec);
        if (strlen(bn) == 0 || strlen(bn) > HLP_NAME_MAX) {
            fprintf(stderr, "mkhlp: bad entry name '%s'\n", bn);
            return 1;
        }
        if (!mode) mode = ends_elf(spec) ? 0755 : 0644;

        FILE *f = fopen(spec, "rb");
        if (!f) { perror(spec); return 1; }
        fseek(f, 0, SEEK_END);
        long sz = ftell(f);
        fseek(f, 0, SEEK_SET);
        if (sz < 0 || off + (uint32_t)sz > HLP_MAX_PAYLOAD) {
            fprintf(stderr, "mkhlp: %s too large\n", spec);
            fclose(f);
            return 1;
        }
        if (fread(payload + off, 1, (size_t)sz, f) != (size_t)sz) {
            fprintf(stderr, "mkhlp: read failed: %s\n", spec);
            fclose(f);
            return 1;
        }
        fclose(f);

        memcpy(ents[i].name, bn, strlen(bn));
        ents[i].size = (uint32_t)sz;
        ents[i].mode = mode;
        ents[i].offset = off;
        off += (uint32_t)sz;
        printf("  %s  %ld bytes  mode=%04o\n", bn, sz, mode);
    }
    memcpy(payload, ents, (size_t)nfiles * sizeof(hlp_entry_t));

    hlp_header_t h;
    memset(&h, 0, sizeof(h));
    h.magic = HLP_MAGIC;
    h.version = HLP_VERSION;
    h.header_size = sizeof(h);
    h.payload_size = off;
    h.payload_crc = crc32c(payload, off);
    h.file_count = (uint32_t)nfiles;
    memcpy(h.name, argv[2], strlen(argv[2]));
    memcpy(h.ver, argv[3], strlen(argv[3]));
    memcpy(h.desc, argv[4], strlen(argv[4]));

    FILE *o = fopen(out, "wb");
    if (!o) { perror(out); return 1; }
    fwrite(&h, sizeof(h), 1, o);
    fwrite(payload, 1, off, o);
    fclose(o);
    printf("mkhlp: %s '%s' %s, %d file(s), payload=%u crc=%08x\n",
           out, argv[2], argv[3], nfiles, off, h.payload_crc);
    return 0;
}
