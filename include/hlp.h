#ifndef HLP_H
#define HLP_H

#include "hilalos.h"

/* Hilal Package (.hlp) v1 - simple flat archive for the app store.
 *
 * Layout:
 *   [hlp_header_t]
 *   [hlp_entry_t x file_count]
 *   [file data]
 *
 * All integers are little endian.  payload_crc is CRC32C over the entry
 * table plus file data.  Names are flat (HFS root), at most 16 chars. */

#define HLP_MAGIC        0x314C5048u   /* "HLP1" */
#define HLP_VERSION      1u
#define HLP_NAME_MAX     16
#define HLP_VER_MAX      8
#define HLP_DESC_MAX     48
#define HLP_MAX_FILES    8
#define HLP_MAX_PAYLOAD  (256u * 1024u)

typedef struct __attribute__((packed)) {
    u32  magic;          /* HLP_MAGIC */
    u32  version;        /* HLP_VERSION */
    u32  header_size;    /* sizeof(hlp_header_t) */
    u32  payload_size;   /* entries + file data */
    u32  payload_crc;    /* CRC32C of payload */
    u32  file_count;
    char name[HLP_NAME_MAX];
    char ver[HLP_VER_MAX];
    char desc[HLP_DESC_MAX];
} hlp_header_t;

typedef struct __attribute__((packed)) {
    char name[HLP_NAME_MAX];
    u32  size;
    u32  mode;           /* POSIX permission bits (0777) */
    u32  offset;         /* offset into the payload */
} hlp_entry_t;

/* Installed-package database, stored as flat HFS file PKG.DB. */
#define PKG_DB_MAGIC     0x31474B50u   /* "PKG1" */
#define PKG_DB_FILE      "PKG.DB"
#define PKG_MAX_PACKAGES 48

typedef struct __attribute__((packed)) {
    char name[HLP_NAME_MAX];
    char ver[HLP_VER_MAX];
    char desc[HLP_DESC_MAX];
    u32  file_count;
    u32  installed;      /* tick at install time */
    char files[HLP_MAX_FILES][HLP_NAME_MAX];
} pkg_rec_t;

typedef struct __attribute__((packed)) {
    u32 magic;           /* PKG_DB_MAGIC */
    u32 count;
} pkg_db_hdr_t;

int pkg_install(const char *path);
int pkg_remove(const char *name);
int pkg_list(void);
int pkg_store(void);

#endif
