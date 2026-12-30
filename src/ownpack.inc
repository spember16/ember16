/* SPDX-License-Identifier: AGPL-3.0-only */
/* Copyright (C) 2026 the EMBER16 authors */
/* [assetspack] EMBER16's own asset set as ONE file: <own dir>/assets.pak (tools/assets_pack.py writes it).
 * Included by skin.c (so the ~30 build / test scripts that compile skin.c need no change).
 *
 * Why one file: the set is ~2,400 small files (1.8 MB of data). On FAT every file takes at least one cluster (9.5 MB at
 * 4 KB clusters, 74 MB at 32 KB on a big stick) and every open scans a large directory (the 6.12 note in skin.c: seconds
 * on a cold start). The pack is read once into RAM; a lookup is a binary search. The font stays a real file next to it
 * (<own dir>/font/ember16.ttf: FreeType and JUCE take a path).
 *
 * Layout (little-endian): "E16PAK02", u32 count, u32 index bytes, then count x {u32 offset, u32 length, u16 name
 * length, name bytes (no 0)} sorted by name (byte order), then the data, then [emergency] u32 CRC-32 (zlib's) of every
 * byte before it. Offsets are from the start of the file. A pack that fails any check is not used at all (the
 * emergency screen; never half a set). Names
 * are relative to the set's folder: "picture/<id>.png", "layout/<id>.lay", "colors.csv", "tokens.csv", "day/...".
 * No pack = the loose folder as before (the Mac build output, tests). */
#include <sys/stat.h>

typedef struct { const char *name; const unsigned char *data; uint32_t len; } ownpack_entry;
static unsigned char *g_pak;                                /* the whole file; NULL = no pack (loose files) */
static ownpack_entry *g_pake; static uint32_t g_npake;
static long long g_pak_stamp[2];                            /* mtime, size: part of the 6.12 decoded-picture pack key */

static uint32_t le32(const unsigned char *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }

static const char *g_pak_why = "";                         /* [emergency] why the pack was refused (log / screen) */
static uint32_t ownpack_crc(const unsigned char *p, size_t n)   /* CRC-32 (IEEE, as zlib's crc32) */
{
    static uint32_t t[256];
    uint32_t c = 0xffffffffu;
    size_t i;
    if (!t[1]) { uint32_t k, j, v; for (k = 0; k < 256; k++) { v = k; for (j = 0; j < 8; j++) v = v & 1 ? 0xedb88320u ^ (v >> 1) : v >> 1; t[k] = v; } }
    for (i = 0; i < n; i++) c = t[(c ^ p[i]) & 255] ^ (c >> 8);
    return c ^ 0xffffffffu;
}

static void ownpack_close(void)
{
    /* the pictures decoded from it are copies, so the buffer can go; pointers into it are only the entries */
    free(g_pak); free(g_pake);
    g_pak = NULL; g_pake = NULL; g_npake = 0;
    g_pak_stamp[0] = g_pak_stamp[1] = 0;
}

/* <dir>/assets.pak -> RAM; returns the entry count, 0 = no pack, -1 = a broken pack (not used) */
static int ownpack_open(const char *dir)
{
    char path[320];
    FILE *f;
    long n;
    uint32_t cnt, ixb, i, p;
    struct stat st;
    char *names;
    ownpack_close();
    if (!dir || !*dir) return 0;
    snprintf(path, sizeof path, "%s/assets.pak", dir);
    if (!(f = fopen(path, "rb"))) return 0;
    if (fstat(fileno(f), &st) == 0) { g_pak_stamp[0] = (long long)st.st_mtime; g_pak_stamp[1] = (long long)st.st_size; }
    fseek(f, 0, SEEK_END); n = ftell(f); fseek(f, 0, SEEK_SET);
    g_pak_why = "assets.pak damaged (size)";
    if (n < 20 || n > 64L * 1024 * 1024 || !(g_pak = malloc((size_t)n))) { fclose(f); ownpack_close(); return -1; }
    g_pak_why = "assets.pak could not be read";
    if (fread(g_pak, 1, (size_t)n, f) != (size_t)n) { fclose(f); ownpack_close(); return -1; }
    fclose(f);
    g_pak_why = "assets.pak is not an EMBER16 pack of this version";
    if (memcmp(g_pak, "E16PAK02", 8)) { ownpack_close(); return -1; }
    g_pak_why = "assets.pak damaged (checksum)";
    if (ownpack_crc(g_pak, (size_t)n - 4) != le32(g_pak + n - 4)) { ownpack_close(); return -1; }
    n -= 4;                                                 /* the data ends before the checksum */
    g_pak_why = "assets.pak damaged (index)";
    cnt = le32(g_pak + 8); ixb = le32(g_pak + 12);
    if (cnt == 0 || cnt > 100000 || 16 + (long)ixb > n) { ownpack_close(); return -1; }
    /* one block: the entries, then their names 0-terminated (copies, so a name can be used as a C string) */
    g_pake = malloc(sizeof *g_pake * cnt + ixb);
    if (!g_pake) { ownpack_close(); return -1; }
    names = (char *)(g_pake + cnt);
    for (i = 0, p = 16; i < cnt; i++) {
        uint32_t off, len, nl;
        if (p + 10 > 16 + ixb) { ownpack_close(); return -1; }
        off = le32(g_pak + p); len = le32(g_pak + p + 4); nl = (uint32_t)g_pak[p + 8] | (uint32_t)g_pak[p + 9] << 8;
        p += 10;
        if (nl == 0 || p + nl > 16 + ixb || (long)off + (long)len > n || off < 16 + ixb) { ownpack_close(); return -1; }
        memcpy(names, g_pak + p, nl); names[nl] = 0;
        g_pake[i].name = names; g_pake[i].data = g_pak + off; g_pake[i].len = len;
        names += nl + 1; p += nl;
        if (i && strcmp(g_pake[i - 1].name, g_pake[i].name) >= 0) { ownpack_close(); return -1; }   /* must be sorted */
    }
    g_npake = cnt;
    g_pak_why = "";
    return (int)cnt;
}

/* a file of the set by its name relative to the set's base folder (with "day/" for the DAY set); NULL = not in it */
static const ownpack_entry *ownpack_find(const char *rel)
{
    uint32_t lo = 0, hi = g_npake;
    while (lo < hi) {
        uint32_t mid = lo + (hi - lo) / 2;
        int c = strcmp(rel, g_pake[mid].name);
        if (!c) return &g_pake[mid];
        if (c < 0) hi = mid; else lo = mid + 1;
    }
    return NULL;
}
