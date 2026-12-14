#include "acpi.h"
#include "io.h"

extern bit_table *g_bit;

static int ready;
static u8 *fadt;
static u64 fadt_phys;
static u64 rsdp_used;
static u64 rsdt_used;
static int rsdt_xsdt;
static u8 *dsdt;
static u64 dsdt_phys;
static u32 pm1a_cnt;
static u32 pm1b_cnt;
static u8 slp_typa = 5;
static u8 slp_typb = 5;
static u8 pm1_cnt_len;
static u8 reset_value;
static u64 reset_addr;
static u8 reset_space;

static int sig4(const u8 *p, const char *s) {
    for (int i = 0; i < 4; i++) if (p[i] != (u8)s[i]) return 0;
    return 1;
}

static int sum_ok(const u8 *p, u32 len) {
    u8 sum = 0;
    for (u32 i = 0; i < len; i++) sum = (u8)(sum + p[i]);
    return sum == 0;
}

/* AML PkgLength: top two bits of the first byte give the number of
 * extra bytes; the encoded value includes the length bytes themselves. */
static u32 aml_pkg_length(const u8 *p, int *used) {
    u8 b0 = p[0];
    int extra = b0 >> 6;
    if (extra == 0) { *used = 1; return b0 & 0x3F; }
    u32 v = b0 & 0x0F;
    v |= (u32)p[1] << 4;
    if (extra >= 2) v |= (u32)p[2] << 12;
    if (extra >= 3) v |= (u32)p[3] << 20;
    *used = extra + 1;
    return v;
}

static int aml_get_int(const u8 **pp, const u8 *end, u8 *out) {
    const u8 *p = *pp;
    if (p >= end) return -1;
    u64 v;
    switch (p[0]) {
    case 0x00: v = 0; p += 1; break;
    case 0x01: v = 1; p += 1; break;
    case 0xFF: v = 0xFF; p += 1; break;
    case 0x0A:
        if (p + 2 > end) return -1;
        v = p[1]; p += 2; break;
    case 0x0B:
        if (p + 3 > end) return -1;
        v = (u64)p[1] | ((u64)p[2] << 8); p += 3; break;
    case 0x0C:
        if (p + 5 > end) return -1;
        v = (u64)p[1] | ((u64)p[2] << 8) |
            ((u64)p[3] << 16) | ((u64)p[4] << 24);
        p += 5; break;
    case 0x0E:
        if (p + 9 > end) return -1;
        v = 0;
        for (int i = 1; i <= 8; i++) v |= (u64)p[i] << (8 * (i - 1));
        p += 9; break;
    default:
        return -1;
    }
    *out = (u8)v;
    *pp = p;
    return 0;
}

/* Find Name(_S5, Package(){SLP_TYPa, SLP_TYPb, ...}) in the DSDT.
 * QEMU declares {0,0}; most real firmware uses {5,5}. */
static void acpi_parse_s5(void) {
    if (!dsdt) return;
    u32 len = *(const u32 *)(dsdt + 4);
    if (len < 36 || len > (1u << 20)) return;
    const u8 *end = dsdt + len;
    for (const u8 *p = dsdt + 36; p + 9 < end; p++) {
        if (p[0] != '_' || p[1] != 'S' || p[2] != '5' || p[3] != '_' ||
            p[4] != 0x12)
            continue;
        const u8 *pl = p + 5;
        int used = 0;
        u32 plen = aml_pkg_length(pl, &used);
        if (used <= 0 || pl + used > end) continue;
        const u8 *pkg = pl + used;
        const u8 *pkg_end = pl + plen;
        if (pkg_end > end || pkg >= pkg_end) continue;
        u8 count = *pkg++;
        if (count < 2) continue;
        u8 a, b;
        if (aml_get_int(&pkg, pkg_end, &a) != 0) continue;
        if (aml_get_int(&pkg, pkg_end, &b) != 0) b = a;
        slp_typa = a & 7;
        slp_typb = b & 7;
        return;
    }
}

static u64 table_addr_from_rsdp(u64 rsdp_phys, int *ok) {
    const u8 *rsdp = (const u8 *)(unsigned long long)rsdp_phys;
    *ok = 0;
    if (!sig4(rsdp, "RSDT") && !(rsdp[0] == 'R' && rsdp[1] == 'S' && rsdp[2] == 'D' &&
                                  rsdp[3] == ' ' && rsdp[4] == 'P' && rsdp[5] == 'T' &&
                                  rsdp[6] == 'R' && rsdp[7] == ' '))
        return 0;
    if (!sum_ok(rsdp, 20)) return 0;
    u8 rev = rsdp[15];
    if (rev >= 2) {
        u32 len = *(const u32 *)(rsdp + 20);
        if (len >= 36 && len <= 4096 && sum_ok(rsdp, len)) {
            u64 xsdt = *(const u64 *)(rsdp + 24);
            if (xsdt) { *ok = 1; return xsdt; }
        }
    }
    u32 rsdt = *(const u32 *)(rsdp + 16);
    if (rsdt) { *ok = 1; return rsdt; }
    return 0;
}

static u8 *find_fadt(u64 rsdt_phys, int xsdt) {
    if (rsdt_phys == 0 || rsdt_phys >= 0x100000000ULL) return 0;
    const u8 *tbl = (const u8 *)(unsigned long long)rsdt_phys;
    u32 len = *(const u32 *)(tbl + 4);
    if (len < 36 || len > (1u << 20)) return 0;
    if (!sig4(tbl, xsdt ? "XSDT" : "RSDT")) return 0;
    u32 esz = xsdt ? 8 : 4;
    u32 n = (len - 36) / esz;
    for (u32 i = 0; i < n; i++) {
        u64 ent = xsdt ? *(const u64 *)(tbl + 36 + i * 8)
                       : *(const u32 *)(tbl + 36 + i * 4);
        if (ent == 0 || ent >= 0x100000000ULL) continue;
        const u8 *h = (const u8 *)(unsigned long long)ent;
        if (!sig4(h, "FACP")) continue;
        u32 flen = *(const u32 *)(h + 4);
        if (flen < 116 || flen > 4096) continue;
        if (!sum_ok(h, flen)) continue;
        return (u8 *)(unsigned long long)ent;
    }
    return 0;
}

static int rsdp_valid(u64 phys) {
    if (phys < 0x1000 || phys >= 0x100000000ULL) return 0;
    const u8 *p = (const u8 *)(unsigned long long)phys;
    if (p[0] != 'R' || p[1] != 'S' || p[2] != 'D' || p[3] != ' ' ||
        p[4] != 'P' || p[5] != 'T' || p[6] != 'R' || p[7] != ' ')
        return 0;
    return sum_ok(p, 20);
}

/* ACPI RSDP may be absent from BIT on some boot paths: scan EBDA + BIOS ROM. */
static u64 find_rsdp_scan(void) {
    for (u64 a = 0xE0000; a < 0x100000; a += 16)
        if (rsdp_valid(a)) return a;
    u16 seg = 0;
    __asm__ volatile("movw 0x40E, %0" : "=r"(seg));
    if (seg) {
        u64 base = (u64)seg << 4;
        for (u64 a = base; a < base + 1024; a += 16)
            if (rsdp_valid(a)) return a;
    }
    return 0;
}

int acpi_init(void) {
    if (ready) return 0;
    u64 rsdp = (g_bit && g_bit->acpi.rsdp) ? g_bit->acpi.rsdp : 0;
    if (!rsdp_valid(rsdp)) rsdp = find_rsdp_scan();
    if (!rsdp) return -1;
    rsdp_used = rsdp;
    int ok = 0;
    u64 rsdt = table_addr_from_rsdp(rsdp, &ok);
    if (!ok || !rsdt) return -1;
    int xsdt = sig4((const u8 *)(unsigned long long)rsdt, "XSDT");
    rsdt_used = rsdt;
    rsdt_xsdt = xsdt;
    fadt = find_fadt(rsdt, xsdt);
    if (!fadt) return -1;
    fadt_phys = (u64)(unsigned long long)fadt;
    pm1a_cnt = *(const u32 *)(fadt + 0x40);
    pm1b_cnt = *(const u32 *)(fadt + 0x44);
    pm1_cnt_len = fadt[0x59];
    reset_value = fadt[0x80];
    reset_space = fadt[0x74];
    reset_addr = *(const u64 *)(fadt + 0x78);

    /* DSDT holds the real SLP_TYP values for S5. */
    u32 dsdt32 = *(const u32 *)(fadt + 0x28);
    if (dsdt32 >= 0x1000) {
        dsdt = (u8 *)(unsigned long long)dsdt32;
        dsdt_phys = dsdt32;
    } else if (fadt[0x08] >= 2 && *(const u32 *)(fadt + 4) >= 0x94) {
        u64 xdsdt = *(const u64 *)(fadt + 0x8C);
        if (xdsdt && xdsdt < 0x100000000ULL) {
            dsdt = (u8 *)(unsigned long long)xdsdt;
            dsdt_phys = xdsdt;
        }
    }
    if (dsdt) {
        u32 dlen = *(const u32 *)(dsdt + 4);
        if (!sig4(dsdt, "DSDT") || dlen < 36 || dlen > (1u << 20) ||
            !sum_ok(dsdt, dlen)) {
            dsdt = 0;
            dsdt_phys = 0;
        }
    }
    acpi_parse_s5();
    ready = 1;
    return 0;
}

int acpi_available(void) { return ready; }
u64 acpi_fadt_phys(void) { return fadt_phys; }
u64 acpi_rsdp_phys(void) { return rsdp_used; }
u64 acpi_dsdt_phys(void) { return dsdt_phys; }

/* Look up any ACPI table by 4-character signature (e.g. "APIC"). */
u64 acpi_find_table(const char *sig) {
    if (!ready && acpi_init() != 0) return 0;
    if (!rsdt_used || rsdt_used >= 0x100000000ULL) return 0;
    const u8 *tbl = (const u8 *)(unsigned long long)rsdt_used;
    u32 len = *(const u32 *)(tbl + 4);
    if (len < 36 || len > (1u << 20)) return 0;
    u32 esz = rsdt_xsdt ? 8 : 4;
    u32 n = (len - 36) / esz;
    for (u32 i = 0; i < n; i++) {
        u64 ent = rsdt_xsdt ? *(const u64 *)(tbl + 36 + i * 8)
                            : *(const u32 *)(tbl + 36 + i * 4);
        if (ent == 0 || ent >= 0x100000000ULL) continue;
        const u8 *h = (const u8 *)(unsigned long long)ent;
        if (!sig4(h, sig)) continue;
        u32 flen = *(const u32 *)(h + 4);
        if (flen < 36 || flen > (1u << 20)) continue;
        if (!sum_ok(h, flen)) continue;
        return ent;
    }
    return 0;
}
u64 acpi_pm1a_cnt(void) { return pm1a_cnt; }
u64 acpi_pm1b_cnt(void) { return pm1b_cnt; }
u8  acpi_slp_typa(void) { return slp_typa; }
u8  acpi_slp_typb(void) { return slp_typb; }

int acpi_poweroff(void) {
    if (!ready && acpi_init() != 0) {
        for (;;) __asm__ volatile("cli; hlt");
    }
    if (pm1_cnt_len == 0 || pm1_cnt_len > 4 || pm1a_cnt == 0) {
        for (;;) __asm__ volatile("cli; hlt");
    }
    u16 val = (u16)(((((u16)slp_typa) & 7u) << 10) | (1u << 13));
    ser_puts("PM1a write ");
    ser_hex((u64)pm1a_cnt);
    ser_puts(" <- ");
    ser_hex((u64)val);
    ser_putc('\n');
    outw((u16)pm1a_cnt, val);
    if (pm1b_cnt && slp_typb != 0) {
        u16 vb = (u16)(((((u16)slp_typb) & 7u) << 10) | (1u << 13));
        outw((u16)pm1b_cnt, vb);
    }
    /* ACPI reset register fallback if firmware ignored S5. */
    if (reset_space == 1 && reset_addr && reset_addr <= 0xFFFF) {
        for (volatile u64 i = 0; i < 20000000ULL; i++) __asm__ volatile("pause");
        outb((u16)reset_addr, reset_value);
    }
    for (;;) __asm__ volatile("cli; hlt");
}
