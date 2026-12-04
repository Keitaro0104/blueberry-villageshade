/*
 * The native loader steps of the runtime, grown one rung at a time:
 * S5a parses the NSO0 header and decompresses the segments (LZ4),
 * reporting sizes plus an FNV-1a hash per segment; S5b also maps each
 * module into memory with final permissions and verifies the bytes from
 * the mapped memory; S5c applies the same-module relocations found via
 * MOD0/.dynamic; S5d loads all three modules together and links each
 * module's imports against the others' exported symbols; S5e then
 * calls the modules' init functions under a signal trap, with every
 * SVC instruction patched to a breakpoint first. The same file
 * compiles on a
 * PC with -DNSO_HOST_TEST for a test harness, so every step is verified
 * against the owner's real dump before it ever ships in the APK.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <stdarg.h>
#include <time.h>

static uint32_t rd32(const unsigned char *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16)
            | ((uint32_t)p[3] << 24);
}

static uint64_t rd64(const unsigned char *p) {
    uint64_t v = 0;
    for (int i = 7; i >= 0; i--) {
        v = (v << 8) | p[i];
    }
    return v;
}

static void wr64(unsigned char *p, uint64_t v) {
    for (int i = 0; i < 8; i++) {
        p[i] = (unsigned char)(v & 0xFF);
        v >>= 8;
    }
}

static void wr32(unsigned char *p, uint32_t v) {
    for (int i = 0; i < 4; i++) {
        p[i] = (unsigned char)(v & 0xFF);
        v >>= 8;
    }
}

static uint64_t fnv1a(const unsigned char *data, size_t len) {
    uint64_t h = 14695981039346656037ULL;
    for (size_t i = 0; i < len; i++) {
        h ^= data[i];
        h *= 1099511628211ULL;
    }
    return h;
}

/* Standard LZ4 block decompression. Returns bytes produced, or -1. */
static long lz4_decompress_block(const unsigned char *src, size_t src_len,
                                 unsigned char *dst, size_t dst_cap) {
    const unsigned char *sp = src;
    const unsigned char *send = src + src_len;
    unsigned char *dp = dst;
    unsigned char *dend = dst + dst_cap;
    while (sp < send) {
        unsigned token = *sp++;
        size_t lit_len = token >> 4;
        if (lit_len == 15) {
            unsigned b;
            do {
                if (sp >= send) return -1;
                b = *sp++;
                lit_len += b;
            } while (b == 255);
        }
        if ((size_t)(send - sp) < lit_len || (size_t)(dend - dp) < lit_len) {
            return -1;
        }
        memcpy(dp, sp, lit_len);
        sp += lit_len;
        dp += lit_len;
        if (sp >= send) break; /* last block is literals only */
        if (send - sp < 2) return -1;
        size_t offset = (size_t)sp[0] | ((size_t)sp[1] << 8);
        sp += 2;
        if (offset == 0 || offset > (size_t)(dp - dst)) return -1;
        size_t match_len = token & 0xF;
        if (match_len == 15) {
            unsigned b;
            do {
                if (sp >= send) return -1;
                b = *sp++;
                match_len += b;
            } while (b == 255);
        }
        match_len += 4;
        if ((size_t)(dend - dp) < match_len) return -1;
        const unsigned char *mp = dp - offset;
        for (size_t i = 0; i < match_len; i++) {
            *dp++ = *mp++;
        }
    }
    return (long)(dp - dst);
}

struct seg {
    const char *name;
    uint32_t file_off;
    uint32_t mem_off;
    uint32_t decomp_size;
    uint32_t comp_size;
    int compressed;
};

/* Appends the inspection report for one NSO file to out. */
static void inspect_one(const char *path, const char *label, char *out,
                        size_t out_cap) {
    size_t used = strlen(out);
    char *w = out + used;
    size_t cap = out_cap - used;
    FILE *f = fopen(path, "rb");
    if (!f) {
        snprintf(w, cap, "native: %s - tidak bisa dibuka\n", label);
        return;
    }
    fseek(f, 0, SEEK_END);
    long file_len = ftell(f);
    fseek(f, 0, SEEK_SET);
    unsigned char *buf = (unsigned char *)malloc((size_t)file_len);
    if (!buf || fread(buf, 1, (size_t)file_len, f) != (size_t)file_len) {
        snprintf(w, cap, "native: %s - gagal dibaca\n", label);
        free(buf);
        fclose(f);
        return;
    }
    fclose(f);
    if (file_len < 0x100 || memcmp(buf, "NSO0", 4) != 0) {
        snprintf(w, cap, "native: %s - bukan NSO0\n", label);
        free(buf);
        return;
    }
    uint32_t flags = rd32(buf + 0x0C);
    char build[41];
    for (int i = 0; i < 20; i++) {
        snprintf(build + i * 2, 3, "%02x", buf[0x40 + i]);
    }
    build[40] = 0;
    int n = snprintf(w, cap,
                     "native: %s (%ld byte), flags 0x%x, build %s\n", label,
                     file_len, flags, build);
    w += n;
    cap -= (size_t)n;

    struct seg segs[3];
    const char *names[3] = {"text", "rodata", "data"};
    for (int i = 0; i < 3; i++) {
        const unsigned char *hdr = buf + 0x10 + i * 0x10;
        segs[i].name = names[i];
        segs[i].file_off = rd32(hdr);
        segs[i].mem_off = rd32(hdr + 4);
        segs[i].decomp_size = rd32(hdr + 8);
        segs[i].comp_size = rd32(buf + 0x60 + i * 4);
        segs[i].compressed = (flags >> i) & 1;
    }
    for (int i = 0; i < 3; i++) {
        struct seg *s = &segs[i];
        unsigned char *dst =
                (unsigned char *)malloc(s->decomp_size ? s->decomp_size : 1);
        long produced = -1;
        uint64_t hash = 0;
        if (dst) {
            if (s->compressed) {
                if (s->file_off + s->comp_size <= (uint32_t)file_len) {
                    produced = lz4_decompress_block(buf + s->file_off,
                                                    s->comp_size, dst,
                                                    s->decomp_size);
                }
            } else if (s->file_off + s->decomp_size <= (uint32_t)file_len) {
                memcpy(dst, buf + s->file_off, s->decomp_size);
                produced = (long)s->decomp_size;
            }
            if (produced > 0) {
                hash = fnv1a(dst, (size_t)produced);
            }
            free(dst);
        }
        n = snprintf(w, cap,
                     "  %s: mem 0x%x, %u -> %ld byte%s, fnv %016llx\n",
                     s->name, s->mem_off, s->compressed ? s->comp_size
                                                        : s->decomp_size,
                     produced,
                     produced == (long)s->decomp_size ? " (pas)" : " (GAGAL)",
                     (unsigned long long)hash);
        w += n;
        cap -= (size_t)n;
    }
    uint32_t bss = rd32(buf + 0x3C);
    snprintf(w, cap, "  bss: %u byte\n", bss);
    free(buf);
}

/* Inspects main, sdk and rtld inside the given exefs folder. */
static void nso_inspect_dir(const char *dir, char *out, size_t out_cap) {
    out[0] = 0;
    const char *names[3] = {"main", "sdk", "rtld"};
    for (int i = 0; i < 3; i++) {
        char path[1024];
        snprintf(path, sizeof(path), "%s/%s", dir, names[i]);
        inspect_one(path, names[i], out, out_cap);
    }
}

/*
 * S5b: map one module into memory the way a real loader lays it out -
 * reserve the whole span, copy each decompressed segment to its memory
 * offset, then set final permissions (text RX, rodata R, data+bss RW).
 * The bytes are verified from the mapped memory itself (FNV must match
 * the decompressed buffer), and the mapping is released afterwards:
 * nothing is executed yet.
 */
static size_t align_up(size_t v, size_t a) {
    return (v + a - 1) & ~(a - 1);
}

static void map_one(const char *path, const char *label, char *out,
                    size_t out_cap) {
    size_t used = strlen(out);
    char *w = out + used;
    size_t cap = out_cap - used;
    FILE *f = fopen(path, "rb");
    if (!f) {
        snprintf(w, cap, "peta: %s - tidak bisa dibuka\n", label);
        return;
    }
    fseek(f, 0, SEEK_END);
    long file_len = ftell(f);
    fseek(f, 0, SEEK_SET);
    unsigned char *buf = (unsigned char *)malloc((size_t)file_len);
    if (!buf || fread(buf, 1, (size_t)file_len, f) != (size_t)file_len) {
        snprintf(w, cap, "peta: %s - gagal dibaca\n", label);
        free(buf);
        fclose(f);
        return;
    }
    fclose(f);
    if (file_len < 0x100 || memcmp(buf, "NSO0", 4) != 0) {
        snprintf(w, cap, "peta: %s - bukan NSO0\n", label);
        free(buf);
        return;
    }
    uint32_t flags = rd32(buf + 0x0C);
    struct seg segs[3];
    const char *names[3] = {"text", "rodata", "data"};
    const char *perm_names[3] = {"RX", "R", "RW"};
    for (int i = 0; i < 3; i++) {
        const unsigned char *hdr = buf + 0x10 + i * 0x10;
        segs[i].name = names[i];
        segs[i].file_off = rd32(hdr);
        segs[i].mem_off = rd32(hdr + 4);
        segs[i].decomp_size = rd32(hdr + 8);
        segs[i].comp_size = rd32(buf + 0x60 + i * 4);
        segs[i].compressed = (flags >> i) & 1;
    }
    uint32_t bss_size = rd32(buf + 0x3C);
    size_t bss_off = (size_t)segs[2].mem_off + segs[2].decomp_size;
    size_t span = bss_off + bss_size;
    for (int i = 0; i < 3; i++) {
        size_t end = (size_t)segs[i].mem_off + segs[i].decomp_size;
        if (end > span) span = end;
    }
    size_t aligned_span = align_up(span, 0x1000);
    unsigned char *base = (unsigned char *)mmap(
            NULL, aligned_span, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (base == MAP_FAILED) {
        snprintf(w, cap, "peta: %s - mmap GAGAL\n", label);
        free(buf);
        return;
    }
    int n = snprintf(w, cap, "peta: %s di %p, rentang %zu byte\n", label,
                     (void *)base, aligned_span);
    w += n;
    cap -= (size_t)n;

    uint64_t expect[3] = {0, 0, 0};
    int copied[3] = {0, 0, 0};
    for (int i = 0; i < 3; i++) {
        struct seg *s = &segs[i];
        unsigned char *tmp =
                (unsigned char *)malloc(s->decomp_size ? s->decomp_size : 1);
        if (!tmp) continue;
        long produced = -1;
        if (s->compressed) {
            if (s->file_off + s->comp_size <= (uint32_t)file_len) {
                produced = lz4_decompress_block(buf + s->file_off,
                                                s->comp_size, tmp,
                                                s->decomp_size);
            }
        } else if (s->file_off + s->decomp_size <= (uint32_t)file_len) {
            memcpy(tmp, buf + s->file_off, s->decomp_size);
            produced = (long)s->decomp_size;
        }
        if (produced == (long)s->decomp_size) {
            expect[i] = fnv1a(tmp, s->decomp_size);
            unsigned char *dst = base + s->mem_off;
            size_t range = align_up(s->decomp_size, 0x1000);
            if (mprotect(dst, range, PROT_READ | PROT_WRITE) == 0) {
                memcpy(dst, tmp, s->decomp_size);
                copied[i] = 1;
            }
        }
        free(tmp);
    }
    /* Final permissions: text RX, rodata R, data through end of span RW
       (that tail range is the data segment plus the zero-filled bss). */
    const int perms[3] = {PROT_READ | PROT_EXEC, PROT_READ,
                          PROT_READ | PROT_WRITE};
    for (int i = 0; i < 2; i++) {
        mprotect(base + segs[i].mem_off,
                 align_up(segs[i].decomp_size, 0x1000), perms[i]);
    }
    mprotect(base + segs[2].mem_off, aligned_span - segs[2].mem_off,
             perms[2]);

    for (int i = 0; i < 3; i++) {
        uint64_t from_mem = copied[i]
                ? fnv1a(base + segs[i].mem_off, segs[i].decomp_size)
                : 0;
        n = snprintf(w, cap, "  %s @ +0x%x [%s], fnv %016llx%s\n",
                     segs[i].name, segs[i].mem_off, perm_names[i],
                     (unsigned long long)from_mem,
                     copied[i] && from_mem == expect[i] ? " (pas)"
                                                        : " (GAGAL)");
        w += n;
        cap -= (size_t)n;
    }
    n = snprintf(w, cap, "  bss @ +0x%zx, %u byte [RW]\n", bss_off, bss_size);
    w += n;
    cap -= (size_t)n;
    munmap(base, aligned_span);
    snprintf(w, cap, "peta: %s dilepas\n", label);
    free(buf);
}

/* Maps main, sdk and rtld inside the given exefs folder. */
static void nso_map_dir(const char *dir, char *out, size_t out_cap) {
    out[0] = 0;
    const char *names[3] = {"main", "sdk", "rtld"};
    for (int i = 0; i < 3; i++) {
        char path[1024];
        snprintf(path, sizeof(path), "%s/%s", dir, names[i]);
        map_one(path, names[i], out, out_cap);
    }
}

/*
 * S5c: relocate one module after mapping it. The module's own MOD0 header
 * (pointed to by the word at image offset 4) locates .dynamic; its RELA and
 * JMPREL tables list every pointer slot the loader must fix. For ABS64
 * (257), GLOB_DAT (1025) and JUMP_SLOT (1026) entries whose symbol is
 * defined inside this same module, the slot becomes
 * base + st_value + addend. Entries naming undefined symbols are imports
 * from another module: counted and left for cross-module linking (S5d).
 * Census on the owner's dump before writing this: zero RELATIVE entries;
 * sdk is nearly self-contained (19017 of 19027 local), main defers all 624
 * of its entries to sdk, rtld defers its 2.
 */
static void reloc_one(const char *path, const char *label, char *out,
                      size_t out_cap) {
    size_t used = strlen(out);
    char *w = out + used;
    size_t cap = out_cap - used;
    FILE *f = fopen(path, "rb");
    if (!f) {
        snprintf(w, cap, "relokasi: %s - tidak bisa dibuka\n", label);
        return;
    }
    fseek(f, 0, SEEK_END);
    long file_len = ftell(f);
    fseek(f, 0, SEEK_SET);
    unsigned char *buf = (unsigned char *)malloc((size_t)file_len);
    if (!buf || fread(buf, 1, (size_t)file_len, f) != (size_t)file_len) {
        snprintf(w, cap, "relokasi: %s - gagal dibaca\n", label);
        free(buf);
        fclose(f);
        return;
    }
    fclose(f);
    if (file_len < 0x100 || memcmp(buf, "NSO0", 4) != 0) {
        snprintf(w, cap, "relokasi: %s - bukan NSO0\n", label);
        free(buf);
        return;
    }
    uint32_t flags = rd32(buf + 0x0C);
    struct seg segs[3];
    const char *names[3] = {"text", "rodata", "data"};
    for (int i = 0; i < 3; i++) {
        const unsigned char *hdr = buf + 0x10 + i * 0x10;
        segs[i].name = names[i];
        segs[i].file_off = rd32(hdr);
        segs[i].mem_off = rd32(hdr + 4);
        segs[i].decomp_size = rd32(hdr + 8);
        segs[i].comp_size = rd32(buf + 0x60 + i * 4);
        segs[i].compressed = (flags >> i) & 1;
    }
    uint32_t bss_size = rd32(buf + 0x3C);
    size_t bss_off = (size_t)segs[2].mem_off + segs[2].decomp_size;
    size_t span = bss_off + bss_size;
    for (int i = 0; i < 3; i++) {
        size_t end = (size_t)segs[i].mem_off + segs[i].decomp_size;
        if (end > span) span = end;
    }
    size_t aligned_span = align_up(span, 0x1000);
    unsigned char *base = (unsigned char *)mmap(
            NULL, aligned_span, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (base == MAP_FAILED) {
        snprintf(w, cap, "relokasi: %s - mmap GAGAL\n", label);
        free(buf);
        return;
    }
    int copied = 1;
    for (int i = 0; i < 3 && copied; i++) {
        struct seg *s = &segs[i];
        unsigned char *tmp =
                (unsigned char *)malloc(s->decomp_size ? s->decomp_size : 1);
        if (!tmp) {
            copied = 0;
            break;
        }
        long produced = -1;
        if (s->compressed) {
            if (s->file_off + s->comp_size <= (uint32_t)file_len) {
                produced = lz4_decompress_block(buf + s->file_off,
                                                s->comp_size, tmp,
                                                s->decomp_size);
            }
        } else if (s->file_off + s->decomp_size <= (uint32_t)file_len) {
            memcpy(tmp, buf + s->file_off, s->decomp_size);
            produced = (long)s->decomp_size;
        }
        if (produced == (long)s->decomp_size) {
            unsigned char *dst = base + s->mem_off;
            size_t range = align_up(s->decomp_size, 0x1000);
            if (mprotect(dst, range, PROT_READ | PROT_WRITE) == 0) {
                memcpy(dst, tmp, s->decomp_size);
            } else {
                copied = 0;
            }
        } else {
            copied = 0;
        }
        free(tmp);
    }
    free(buf);
    if (!copied) {
        snprintf(w, cap, "relokasi: %s - segmen gagal disalin\n", label);
        munmap(base, aligned_span);
        return;
    }

    uint32_t mod0_off = rd32(base + 4);
    if (mod0_off + 28 > span || memcmp(base + mod0_off, "MOD0", 4) != 0) {
        snprintf(w, cap, "relokasi: %s - MOD0 tidak ketemu\n", label);
        munmap(base, aligned_span);
        return;
    }
    unsigned char *mod0 = base + mod0_off;
    size_t dyn_off = (size_t)mod0_off + rd32(mod0 + 4);
    uint64_t rela = 0, relasz = 0, jmprel = 0, pltrelsz = 0, symtab = 0,
             strtab = 0;
    for (size_t d = dyn_off; d + 16 <= span; d += 16) {
        int64_t tag = (int64_t)rd64(base + d);
        uint64_t val = rd64(base + d + 8);
        if (tag == 0) break;
        switch (tag) {
            case 7: rela = val; break;
            case 8: relasz = val; break;
            case 23: jmprel = val; break;
            case 2: pltrelsz = val; break;
            case 6: symtab = val; break;
            case 5: strtab = val; break;
            default: break;
        }
    }
    long applied = 0, deferred = 0, other = 0, verified = 0;
    char examples[2][192];
    int n_examples = 0;
    uint64_t tables[2][2] = {{rela, relasz}, {jmprel, pltrelsz}};
    for (int t = 0; t < 2; t++) {
        uint64_t tab = tables[t][0], tsz = tables[t][1];
        if (tab == 0 || tsz == 0 || tab + tsz > span) continue;
        for (uint64_t e = tab; e + 24 <= tab + tsz; e += 24) {
            uint64_t off = rd64(base + e);
            uint64_t info = rd64(base + e + 8);
            int64_t add = (int64_t)rd64(base + e + 16);
            uint32_t type = (uint32_t)info;
            uint32_t sym = (uint32_t)(info >> 32);
            if (type != 257 && type != 1025 && type != 1026) {
                other++;
                continue;
            }
            if (off + 8 > span) {
                other++;
                continue;
            }
            uint64_t value;
            const unsigned char *sym_ent = NULL;
            if (sym == 0) {
                value = (uint64_t)base + (uint64_t)add;
            } else {
                if (symtab == 0 || symtab + (uint64_t)sym * 24 + 24 > span) {
                    other++;
                    continue;
                }
                sym_ent = base + symtab + (size_t)sym * 24;
                uint16_t shndx = (uint16_t)(sym_ent[6] | (sym_ent[7] << 8));
                if (shndx == 0) {
                    deferred++;
                    continue;
                }
                value = (uint64_t)base + rd64(sym_ent + 8) + (uint64_t)add;
            }
            wr64(base + off, value);
            applied++;
            if (rd64(base + off) == value && value >= (uint64_t)base &&
                value < (uint64_t)base + span) {
                verified++;
            }
            if (sym_ent != NULL && n_examples < 2 && strtab != 0) {
                uint32_t name_off = rd32(sym_ent);
                if (strtab + name_off < span) {
                    const char *sn = (const char *)(base + strtab + name_off);
                    size_t avail = span - (size_t)(strtab + name_off);
                    char clean[49];
                    size_t k = 0;
                    while (k < 48 && k < avail && sn[k] != '\0') {
                        clean[k] = (sn[k] >= 32 && sn[k] < 127) ? sn[k] : '?';
                        k++;
                    }
                    clean[k] = '\0';
                    snprintf(examples[n_examples], sizeof(examples[0]),
                             "  contoh: %s @ +0x%llx -> 0x%llx\n", clean,
                             (unsigned long long)off,
                             (unsigned long long)value);
                    n_examples++;
                }
            }
        }
    }
    /* Final permissions, same as the mapping step. */
    const int perms[3] = {PROT_READ | PROT_EXEC, PROT_READ,
                          PROT_READ | PROT_WRITE};
    for (int i = 0; i < 2; i++) {
        mprotect(base + segs[i].mem_off,
                 align_up(segs[i].decomp_size, 0x1000), perms[i]);
    }
    mprotect(base + segs[2].mem_off, aligned_span - segs[2].mem_off, perms[2]);

    int n = snprintf(w, cap,
                     "relokasi: %s - MOD0 @ +0x%x, .dynamic @ +0x%zx\n",
                     label, mod0_off, dyn_off);
    w += n;
    cap -= (size_t)n;
    n = snprintf(w, cap,
                 "  %ld diterapkan (simbol lokal), %ld impor ditunda, "
                 "%ld lain; terverifikasi %ld\n",
                 applied, deferred, other, verified);
    w += n;
    cap -= (size_t)n;
    for (int i = 0; i < n_examples; i++) {
        n = snprintf(w, cap, "%s", examples[i]);
        w += n;
        cap -= (size_t)n;
    }
    munmap(base, aligned_span);
}

/* Relocates main, sdk and rtld inside the given exefs folder. */
static int nso_reloc_dir(const char *dir, char *out, size_t out_len) {
    out[0] = 0;
    const char *names[3] = {"main", "sdk", "rtld"};
    for (int i = 0; i < 3; i++) {
        char path[1024];
        snprintf(path, sizeof(path), "%s/%s", dir, names[i]);
        reloc_one(path, names[i], out, out_len);
    }
    return 0;
}


/*
 * S5d: cross-module linking. All three modules are mapped at the same
 * time; after the same-module relocations (S5c), every relocation entry
 * that named an undefined symbol is looked up by name in the defined
 * dynamic symbols of all loaded modules, and the slot is filled with
 * definer_base + st_value + addend. Census on the owner's dump: main
 * links 213 of its 624 imports into sdk/rtld and defers 411 - nearly all
 * Nmpl framework symbols, which no module's dynamic table defines; main's
 * DT_NEEDED records them as build-time .nrs import libraries
 * (NmplDLL.nrs, lz4.nrs) from the developer's machine. sdk links 10/10
 * and rtld 2/2. Unresolved entries are reported, never faked.
 */
struct link_mod {
    const char *label;
    unsigned char *base;
    size_t span;
    size_t aligned_span;
    struct seg segs[3];
    uint32_t bss_size;
    uint64_t rela, relasz, jmprel, pltrelsz, symtab, strtab;
    uint64_t init, init_array, init_arraysz;
    uint64_t dyn_end;
    long nsyms;
    int loaded;
};

static long count_dynsyms(unsigned char *base, uint64_t hash, uint64_t gnu_hash,
                          uint64_t symtab, uint64_t strtab, size_t span) {
    if (hash != 0 && hash + 8 <= span) {
        return (long)rd32(base + hash + 4); /* SysV hash nchain */
    }
    if (gnu_hash != 0 && gnu_hash + 16 <= span) {
        unsigned char *g = base + gnu_hash;
        uint32_t nbuckets = rd32(g), symoff = rd32(g + 4), bloom = rd32(g + 8);
        unsigned char *buckets = g + 16 + (size_t)bloom * 8;
        unsigned char *chain = buckets + (size_t)nbuckets * 4;
        uint32_t mx = 0;
        for (uint32_t i = 0; i < nbuckets; i++) {
            uint32_t b = rd32(buckets + i * 4);
            if (b > mx) mx = b;
        }
        if (mx >= symoff) {
            uint32_t idx = mx;
            while ((rd32(chain + (size_t)(idx - symoff) * 4) & 1) == 0) {
                idx++;
            }
            return (long)idx + 1;
        }
    }
    if (strtab > symtab) {
        return (long)((strtab - symtab) / 24);
    }
    return 0;
}

static int load_link_mod(const char *dir, struct link_mod *m, char *out,
                         size_t out_cap) {
    size_t used = strlen(out);
    char *w = out + used;
    size_t cap = out_cap - used;
    char path[1024];
    snprintf(path, sizeof(path), "%s/%s", dir, m->label);
    FILE *f = fopen(path, "rb");
    if (!f) {
        snprintf(w, cap, "tautan: %s - tidak bisa dibuka\n", m->label);
        return -1;
    }
    fseek(f, 0, SEEK_END);
    long file_len = ftell(f);
    fseek(f, 0, SEEK_SET);
    unsigned char *buf = (unsigned char *)malloc((size_t)file_len);
    if (!buf || fread(buf, 1, (size_t)file_len, f) != (size_t)file_len) {
        snprintf(w, cap, "tautan: %s - gagal dibaca\n", m->label);
        free(buf);
        fclose(f);
        return -1;
    }
    fclose(f);
    if (file_len < 0x100 || memcmp(buf, "NSO0", 4) != 0) {
        snprintf(w, cap, "tautan: %s - bukan NSO0\n", m->label);
        free(buf);
        return -1;
    }
    uint32_t flags = rd32(buf + 0x0C);
    const char *names[3] = {"text", "rodata", "data"};
    for (int i = 0; i < 3; i++) {
        const unsigned char *hdr = buf + 0x10 + i * 0x10;
        m->segs[i].name = names[i];
        m->segs[i].file_off = rd32(hdr);
        m->segs[i].mem_off = rd32(hdr + 4);
        m->segs[i].decomp_size = rd32(hdr + 8);
        m->segs[i].comp_size = rd32(buf + 0x60 + i * 4);
        m->segs[i].compressed = (flags >> i) & 1;
    }
    m->bss_size = rd32(buf + 0x3C);
    size_t bss_off = (size_t)m->segs[2].mem_off + m->segs[2].decomp_size;
    size_t span = bss_off + m->bss_size;
    for (int i = 0; i < 3; i++) {
        size_t end = (size_t)m->segs[i].mem_off + m->segs[i].decomp_size;
        if (end > span) span = end;
    }
    m->span = span;
    m->aligned_span = align_up(span, 0x1000);
    m->base = (unsigned char *)mmap(NULL, m->aligned_span, PROT_NONE,
                                    MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (m->base == MAP_FAILED) {
        snprintf(w, cap, "tautan: %s - mmap GAGAL\n", m->label);
        free(buf);
        return -1;
    }
    int copied = 1;
    for (int i = 0; i < 3 && copied; i++) {
        struct seg *s = &m->segs[i];
        unsigned char *tmp =
                (unsigned char *)malloc(s->decomp_size ? s->decomp_size : 1);
        if (!tmp) {
            copied = 0;
            break;
        }
        long produced = -1;
        if (s->compressed) {
            if (s->file_off + s->comp_size <= (uint32_t)file_len) {
                produced = lz4_decompress_block(buf + s->file_off,
                                                s->comp_size, tmp,
                                                s->decomp_size);
            }
        } else if (s->file_off + s->decomp_size <= (uint32_t)file_len) {
            memcpy(tmp, buf + s->file_off, s->decomp_size);
            produced = (long)s->decomp_size;
        }
        if (produced == (long)s->decomp_size) {
            unsigned char *dst = m->base + s->mem_off;
            if (mprotect(dst, align_up(s->decomp_size, 0x1000),
                         PROT_READ | PROT_WRITE) == 0) {
                memcpy(dst, tmp, s->decomp_size);
            } else {
                copied = 0;
            }
        } else {
            copied = 0;
        }
        free(tmp);
    }
    free(buf);
    if (!copied) {
        snprintf(w, cap, "tautan: %s - segmen gagal disalin\n", m->label);
        munmap(m->base, m->aligned_span);
        return -1;
    }
    uint32_t mod0_off = rd32(m->base + 4);
    if (mod0_off + 28 > span || memcmp(m->base + mod0_off, "MOD0", 4) != 0) {
        snprintf(w, cap, "tautan: %s - MOD0 tidak ketemu\n", m->label);
        munmap(m->base, m->aligned_span);
        return -1;
    }
    unsigned char *mod0 = m->base + mod0_off;
    size_t dyn_off = (size_t)mod0_off + rd32(mod0 + 4);
    uint64_t hash = 0, gnu_hash = 0;
    m->rela = m->relasz = m->jmprel = m->pltrelsz = m->symtab = m->strtab = 0;
    m->init = m->init_array = m->init_arraysz = 0;
    m->dyn_end = dyn_off;
    for (size_t d = dyn_off; d + 16 <= span; d += 16) {
        int64_t tag = (int64_t)rd64(m->base + d);
        uint64_t val = rd64(m->base + d + 8);
        m->dyn_end = d + 16;
        if (tag == 0) break;
        switch (tag) {
            case 7: m->rela = val; break;
            case 8: m->relasz = val; break;
            case 23: m->jmprel = val; break;
            case 2: m->pltrelsz = val; break;
            case 6: m->symtab = val; break;
            case 5: m->strtab = val; break;
            case 12: m->init = val; break;
            case 25: m->init_array = val; break;
            case 27: m->init_arraysz = val; break;
            case 4: hash = val; break;
            case 0x6ffffef5: gnu_hash = val; break;
            default: break;
        }
    }
    m->nsyms = count_dynsyms(m->base, hash, gnu_hash, m->symtab, m->strtab,
                              span);
    m->loaded = 1;
    return 0;
}

static const unsigned char *link_sym(struct link_mod *m, uint32_t idx) {
    if (idx >= (uint32_t)m->nsyms) return NULL;
    if (m->symtab + (uint64_t)idx * 24 + 24 > m->span) return NULL;
    return m->base + m->symtab + (size_t)idx * 24;
}

static const char *link_sym_name(struct link_mod *m, const unsigned char *ent) {
    uint32_t off = rd32(ent);
    if (m->strtab + off >= m->span) return "";
    return (const char *)(m->base + m->strtab + off);
}

/* Same-module relocations, the S5c pass, on an already-mapped module. */
static long link_apply_local(struct link_mod *m) {
    long applied = 0;
    uint64_t tables[2][2] = {{m->rela, m->relasz}, {m->jmprel, m->pltrelsz}};
    for (int t = 0; t < 2; t++) {
        uint64_t tab = tables[t][0], tsz = tables[t][1];
        if (tab == 0 || tsz == 0 || tab + tsz > m->span) continue;
        for (uint64_t e = tab; e + 24 <= tab + tsz; e += 24) {
            uint64_t off = rd64(m->base + e);
            uint64_t info = rd64(m->base + e + 8);
            int64_t add = (int64_t)rd64(m->base + e + 16);
            uint32_t type = (uint32_t)info;
            uint32_t sym = (uint32_t)(info >> 32);
            if (type != 257 && type != 1025 && type != 1026) continue;
            if (off + 8 > m->span || sym == 0) continue;
            const unsigned char *ent = link_sym(m, sym);
            if (ent == NULL) continue;
            uint16_t shndx = (uint16_t)(ent[6] | (ent[7] << 8));
            if (shndx == 0) continue;
            wr64(m->base + off, (uint64_t)m->base + rd64(ent + 8) +
                                        (uint64_t)add);
            applied++;
        }
    }
    return applied;
}

static void link_apply_cross(struct link_mod *m, struct link_mod *mods,
                             long *linked_out, long *unresolved_out,
                             char examples[][192], int *n_examples) {
    long linked = 0, unresolved = 0;
    uint64_t tables[2][2] = {{m->rela, m->relasz}, {m->jmprel, m->pltrelsz}};
    for (int t = 0; t < 2; t++) {
        uint64_t tab = tables[t][0], tsz = tables[t][1];
        if (tab == 0 || tsz == 0 || tab + tsz > m->span) continue;
        for (uint64_t e = tab; e + 24 <= tab + tsz; e += 24) {
            uint64_t off = rd64(m->base + e);
            uint64_t info = rd64(m->base + e + 8);
            int64_t add = (int64_t)rd64(m->base + e + 16);
            uint32_t type = (uint32_t)info;
            uint32_t sym = (uint32_t)(info >> 32);
            if (type != 257 && type != 1025 && type != 1026) continue;
            if (off + 8 > m->span || sym == 0) continue;
            const unsigned char *ent = link_sym(m, sym);
            if (ent == NULL) continue;
            uint16_t shndx = (uint16_t)(ent[6] | (ent[7] << 8));
            if (shndx != 0) continue; /* already done in the local pass */
            const char *name = link_sym_name(m, ent);
            uint64_t value = 0;
            int found = 0;
            for (int j = 0; j < 3 && !found; j++) {
                struct link_mod *d = &mods[j];
                if (!d->loaded) continue;
                for (long k = 0; k < d->nsyms; k++) {
                    const unsigned char *de = link_sym(d, (uint32_t)k);
                    if (de == NULL) continue;
                    uint16_t dsh = (uint16_t)(de[6] | (de[7] << 8));
                    if (dsh == 0) continue;
                    if (strcmp(link_sym_name(d, de), name) == 0) {
                        value = (uint64_t)d->base + rd64(de + 8) +
                                (uint64_t)add;
                        found = 1;
                        break;
                    }
                }
            }
            if (found) {
                wr64(m->base + off, value);
                if (rd64(m->base + off) == value) {
                    linked++;
                }
            } else {
                unresolved++;
                if (*n_examples < 3) {
                    char clean[49];
                    size_t k = 0;
                    while (k < 48 && name[k] != '\0') {
                        clean[k] = (name[k] >= 32 && name[k] < 127)
                                           ? name[k]
                                           : '?';
                        k++;
                    }
                    clean[k] = '\0';
                    snprintf(examples[*n_examples], 192,
                             "  belum ketemu: %s\n", clean);
                    (*n_examples)++;
                }
            }
        }
    }
    *linked_out = linked;
    *unresolved_out = unresolved;
}

static void link_set_perms(struct link_mod *m) {
    const int perms[3] = {PROT_READ | PROT_EXEC, PROT_READ,
                          PROT_READ | PROT_WRITE};
    for (int i = 0; i < 2; i++) {
        mprotect(m->base + m->segs[i].mem_off,
                 align_up(m->segs[i].decomp_size, 0x1000), perms[i]);
    }
    mprotect(m->base + m->segs[2].mem_off,
             m->aligned_span - m->segs[2].mem_off, perms[2]);
}

/* Loads main, sdk and rtld together, relocates and links them. */
static int nso_link_dir(const char *dir, char *out, size_t out_len) {
    out[0] = 0;
    struct link_mod mods[3];
    const char *labels[3] = {"main", "sdk", "rtld"};
    memset(mods, 0, sizeof(mods));
    for (int i = 0; i < 3; i++) {
        mods[i].label = labels[i];
        if (load_link_mod(dir, &mods[i], out, out_len) != 0) {
            for (int j = 0; j < 3; j++) {
                if (mods[j].loaded) munmap(mods[j].base, mods[j].aligned_span);
            }
            return -1;
        }
    }
    long total_syms = 0;
    for (int i = 0; i < 3; i++) {
        total_syms += mods[i].nsyms;
    }
    size_t used = strlen(out);
    char *w = out + used;
    size_t cap = out_len - used;
    int n = snprintf(w, cap,
                     "tautan: 3 modul dimuat bersamaan, %ld simbol dinamis "
                     "total\n",
                     total_syms);
    w += n;
    cap -= (size_t)n;
    for (int i = 0; i < 3; i++) {
        struct link_mod *m = &mods[i];
        long local = link_apply_local(m);
        long linked = 0, unresolved = 0;
        char examples[3][192];
        int n_examples = 0;
        link_apply_cross(m, mods, &linked, &unresolved, examples,
                         &n_examples);
        n = snprintf(w, cap,
                     "tautan: %s @ %p - lokal %ld, impor tertaut %ld, "
                     "belum ketemu %ld\n",
                     m->label, (void *)m->base, local, linked, unresolved);
        w += n;
        cap -= (size_t)n;
        for (int k = 0; k < n_examples; k++) {
            n = snprintf(w, cap, "%s", examples[k]);
            w += n;
            cap -= (size_t)n;
        }
        link_set_perms(m);
    }
    for (int i = 0; i < 3; i++) {
        munmap(mods[i].base, mods[i].aligned_span);
    }
    return 0;
}


/*
 * S5e: the first execution stage. The three modules are loaded and
 * linked as in S5d, then every SVC instruction in the text segments is
 * patched to a BRK: on Horizon the SVC id is the instruction immediate,
 * but on Linux the same instruction would enter the Linux kernel with a
 * garbage syscall number, so the guest must never execute one raw.
 * With the patch, reaching a kernel request raises SIGTRAP and we learn
 * exactly which SVC the game asked for first. The modules' init
 * functions (DT_INIT, then .init_array, in sdk -> main order) are then
 * called one by one on a dedicated thread, each call trapped. rtld is
 * skipped since S5f: this runtime replaces the loader, and the S5e
 * phone run proved rtld's init expects the kernel entry contract (it
 * stopped dereferencing a raw module-relative offset, rtld+0x1c54):
 * signals are caught, recorded (signal, PC as module+offset, fault
 * address, SVC id) and the run stops at the first trap. A watchdog in
 * the caller abandons (and leaks, deliberately) a run that does not
 * finish in time. On non-ARM64 hosts only the census runs.
 */
#ifdef __aarch64__
#include <pthread.h>
#include <setjmp.h>
#include <signal.h>
#include <ucontext.h>
#include <unistd.h>
#endif

struct svc_site {
    unsigned char *addr;
    uint32_t imm;
};
static struct svc_site *g_sites = NULL;
static size_t g_sites_n = 0, g_sites_cap = 0;

static long patch_svc_sites(struct link_mod *m) {
    long count = 0;
    unsigned char *text = m->base + m->segs[0].mem_off;
    size_t len = m->segs[0].decomp_size;
    for (size_t o = 0; o + 4 <= len; o += 4) {
        uint32_t insn = rd32(text + o);
        if ((insn & 0xFFE0001Fu) == 0xD4000001u) {
            if (g_sites_n == g_sites_cap) {
                size_t ncap = g_sites_cap ? g_sites_cap * 2 : 1024;
                struct svc_site *ns = (struct svc_site *)realloc(
                        g_sites, ncap * sizeof(struct svc_site));
                if (ns == NULL) {
                    return count;
                }
                g_sites = ns;
                g_sites_cap = ncap;
            }
            g_sites[g_sites_n].addr = text + o;
            g_sites[g_sites_n].imm = (insn >> 5) & 0xFFFF;
            g_sites_n++;
            wr32(text + o, 0xD4200000u); /* BRK #0 */
            count++;
        }
    }
    return count;
}

#ifdef __aarch64__
static sigjmp_buf g_jmp;
static volatile int g_trap_set = 0;
static volatile int g_trap_sig = 0;
static volatile unsigned long g_trap_pc = 0;
static volatile unsigned long g_trap_addr = 0;
static volatile unsigned long g_trap_regs[9];
static volatile unsigned long g_trap_sp = 0;
/* S5h: the mini-kernel's answered-SVC counters, indexed by SVC id. */
static volatile long g_svc_answered[256];

/* S5k.1: guest TLS by fault emulation. S5k installed a fake block
 * in TPIDR_EL0 for the whole guest run; an independent review
 * pointed out that Android's signal chain (libsigchain/ART) and
 * Bionic read that register as the HOST thread's identity, so the
 * first trap of the run was delivered into machinery reading zeros
 * - the process died before any report could be written (the S5k
 * phone test: blank screen, app closed, no new log). TPIDR_EL0 is
 * therefore never touched now. The guest still reads its thread
 * pointer as 0 and faults on the dereference; the trap handler
 * recognises a load/store whose address came from that null base,
 * performs the access against g_tls_block instead (the block
 * emulates guest addresses [0, GUEST_TLS_SIZE)) and resumes the
 * guest. The block holds the one pointer the S5j log proved: the
 * fake thread struct at +0x1f8, tid 1 at struct+0x1b0. */
#define GUEST_TLS_SIZE 0x10000
static unsigned char *g_tls_block = NULL;
static unsigned char *g_guest_thread = NULL;
static volatile long g_tls_emu = 0;
static volatile unsigned long g_tls_emu_first_pc = 0;
static volatile int g_guest_running = 0;
static unsigned long g_mod_base[3];
static unsigned long g_mod_span[3];

/* S5l: the raw-offset safety net. The S5k.1 phone test stopped at
 * a call through a raw function pointer (0x5ebbac, stored in a
 * libc++ vtable-like table in sdk data that no RELA entry covers -
 * the same loader-fixup family as the descriptor block and the
 * init_array). Two more emulation counters: data accesses through
 * raw module offsets, and instruction fetches at raw offsets
 * (calls/jumps through unfixed pointers), plus the LR the trap
 * report now records. */
static volatile long g_data_emu = 0;
static volatile unsigned long g_data_emu_first_pc = 0;
static volatile long g_jump_emu = 0;
static volatile unsigned long g_jump_emu_first = 0;
static volatile int g_jump_emu_first_mod = -1;
static volatile unsigned long g_trap_lr = 0;

/* S5m: last-activity markers, updated by every successful
 * emulation, so the watchdog can snapshot WHERE the guest was
 * last seen making progress before it abandons the thread
 * (the S5l phone test timed out with zero evidence). */
static volatile int g_last_act_kind = 0; /* 1 TLS, 2 data, 3 jump */
static volatile unsigned long g_last_act_pc = 0;
static volatile unsigned long g_last_jump_off = 0;
static volatile int g_last_jump_mod = -1;

/* S5n: loop detector. A short cycle of faulting PCs (period 1, 2
 * or 4 over the last 8 emulations) that repeats ~125k times
 * (~1M emulations) without any other progress is, for init code,
 * a stuck loop - the handler then stops the run and reports it
 * instead of burning the whole watchdog on it. Answered SVCs
 * reset the history: they are progress of another kind. */
static volatile unsigned long g_emu_hist[8];
static volatile long g_emu_cycle_run = 0;
static volatile int g_loop_suspected = 0;

static int emu_cycle_trip(unsigned long pc) {
    for (int i = 0; i < 7; i++) {
        g_emu_hist[i] = g_emu_hist[i + 1];
    }
    g_emu_hist[7] = pc;
    int cyclic = 0;
    if (g_emu_hist[7] == g_emu_hist[6] &&
        g_emu_hist[6] == g_emu_hist[5] &&
        g_emu_hist[5] == g_emu_hist[4]) {
        cyclic = 1; /* period 1 */
    } else if (g_emu_hist[7] == g_emu_hist[5] &&
               g_emu_hist[6] == g_emu_hist[4] &&
               g_emu_hist[5] == g_emu_hist[3] &&
               g_emu_hist[4] == g_emu_hist[2]) {
        cyclic = 1; /* period 2 */
    } else if (g_emu_hist[7] == g_emu_hist[3] &&
               g_emu_hist[6] == g_emu_hist[2] &&
               g_emu_hist[5] == g_emu_hist[1] &&
               g_emu_hist[4] == g_emu_hist[0]) {
        cyclic = 1; /* period 4 */
    }
    if (cyclic) {
        g_emu_cycle_run++;
    } else {
        g_emu_cycle_run = 0;
    }
    return g_emu_cycle_run > 125000;
}

static void emu_cycle_reset(void) {
    for (int i = 0; i < 8; i++) {
        g_emu_hist[i] = 0;
    }
    g_emu_cycle_run = 0;
}

static int module_index_of(unsigned long addr) {
    for (int i = 0; i < 3; i++) {
        if (addr >= g_mod_base[i] &&
            addr < g_mod_base[i] + g_mod_span[i]) {
            return i;
        }
    }
    return -1;
}

static void guest_tls_setup(void) {
    if (g_tls_block != NULL) {
        return;
    }
    g_guest_thread = (unsigned char *)calloc(1, 0x1000);
    g_tls_block = (unsigned char *)calloc(1, GUEST_TLS_SIZE);
    if (g_guest_thread == NULL || g_tls_block == NULL) {
        g_tls_block = NULL;
        return;
    }
    *(uint32_t *)(g_guest_thread + 0x1b0) = 1;
    /* S5n: the thread struct carries an intrusive list (sentinel
     * at +0x1d0, head at +0x1d8) that its constructor at
     * sdk+0x1421c4 leaves SELF-LINKED (empty list: both fields
     * point at the sentinel). Our constructor never runs, so the
     * fields would stay zero - and the key-clear walk at
     * sdk+0x1420d0 then follows a null node forever (the S5m phone
     * test counted 19M emulated accesses in that spin). Write the
     * self-link the constructor would have written. */
    *(unsigned long *)(g_guest_thread + 0x1d0) =
            (unsigned long)(g_guest_thread + 0x1d0);
    *(unsigned long *)(g_guest_thread + 0x1d8) =
            (unsigned long)(g_guest_thread + 0x1d0);
    *(unsigned long *)(g_tls_block + 0x1f8) =
            (unsigned long)g_guest_thread;
}

/*
 * Emulate one guest load/store whose address was computed from
 * the null thread pointer. The instruction must be a scalar
 * load/store with unsigned immediate offset (the class musl's TLS
 * accessors use) and its effective address must equal the fault
 * address - for a null-based access that address IS the TLS
 * offset. The access runs against g_tls_block + fault_addr, the
 * result register is written back and the PC steps over the
 * instruction. Returns 1 when emulated.
 */
static int tls_emu_access(ucontext_t *uc, unsigned long pc,
                          unsigned long fa,
                          unsigned char *backing) {
    uint32_t insn = *(const uint32_t *)pc;
    if ((insn & 0x3B000000u) != 0x39000000u) {
        return 0;
    }
    unsigned size = insn >> 30;
    unsigned opc = (insn >> 22) & 3u;
    unsigned imm12 = (insn >> 10) & 0xFFFu;
    unsigned rn = (insn >> 5) & 31u;
    unsigned rt = insn & 31u;
    unsigned long base = (rn == 31)
            ? (unsigned long)uc->uc_mcontext.sp
            : (unsigned long)uc->uc_mcontext.regs[rn];
    if (base + ((unsigned long)imm12 << size) != fa) {
        return 0;
    }
    unsigned nbytes = 1u << size;
    void *host = (void *)(backing + fa);
    if (opc == 0) {
        unsigned long v = (rt == 31)
                ? 0 : (unsigned long)uc->uc_mcontext.regs[rt];
        memcpy(host, &v, nbytes);
    } else {
        unsigned long v = 0;
        memcpy(&v, host, nbytes);
        if (opc != 1) {
            if (size == 0) {
                v = (unsigned long)(long long)(signed char)v;
            } else if (size == 1) {
                v = (unsigned long)(long long)(short)v;
            } else if (size == 2) {
                v = (unsigned long)(long long)(int)v;
            }
        }
        if (rt != 31) {
            uc->uc_mcontext.regs[rt] = (unsigned long long)v;
        }
    }
    uc->uc_mcontext.pc = (unsigned long long)(pc + 4);
    return 1;
}

static void trap_handler(int sig, siginfo_t *info, void *uctx) {
    ucontext_t *uc = (ucontext_t *)uctx;
    if (sig == SIGSEGV && g_guest_running) {
        unsigned long pc = (unsigned long)uc->uc_mcontext.pc;
        unsigned long fa = (unsigned long)info->si_addr;
        int trip = emu_cycle_trip(pc);
        if (trip) {
            g_loop_suspected = 1;
        }
        int pc_mod = module_index_of(pc);
        if (pc_mod >= 0) {
            /* Data access through a raw pointer (the TLS block for
             * small offsets, the caller's own module image for
             * larger ones). The decoder verifies the instruction
             * really computed this address. */
            if (!trip && g_tls_block != NULL && fa < GUEST_TLS_SIZE &&
                tls_emu_access(uc, pc, fa, g_tls_block)) {
                if (g_tls_emu == 0) {
                    g_tls_emu_first_pc = pc;
                }
                g_tls_emu++;
                g_last_act_kind = 1;
                g_last_act_pc = pc;
                return;
            }
            if (!trip && fa >= GUEST_TLS_SIZE &&
                fa < g_mod_span[pc_mod] &&
                tls_emu_access(uc, pc, fa,
                               (unsigned char *)g_mod_base[pc_mod])) {
                if (g_data_emu == 0) {
                    g_data_emu_first_pc = pc;
                }
                g_data_emu++;
                g_last_act_kind = 2;
                g_last_act_pc = pc;
                return;
            }
        }
        /* Instruction fetch at a raw offset: a call or jump through
         * a pointer the console loader would have base-fixed. The
         * PC is unmapped here, so nothing may dereference it; the
         * target module is the caller's (from LR) when it covers
         * the offset, else the one module that covers it. */
        if (!trip && fa == pc && pc >= 0x1000) {
            unsigned long lr =
                    (unsigned long)uc->uc_mcontext.regs[30];
            int lr_mod = module_index_of(lr);
            int target = -1;
            if (lr_mod >= 0 && pc < g_mod_span[lr_mod]) {
                target = lr_mod;
            } else {
                int cover = -1, ncover = 0;
                for (int i = 0; i < 3; i++) {
                    if (pc < g_mod_span[i]) {
                        cover = i;
                        ncover++;
                    }
                }
                if (ncover == 1) {
                    target = cover;
                }
            }
            if (target >= 0) {
                if (g_jump_emu == 0) {
                    g_jump_emu_first = pc;
                    g_jump_emu_first_mod = target;
                }
                g_jump_emu++;
                g_last_act_kind = 3;
                g_last_act_pc = lr;
                g_last_jump_off = pc;
                g_last_jump_mod = target;
                uc->uc_mcontext.pc =
                        (unsigned long long)(g_mod_base[target] + pc);
                return;
            }
        }
    }
    if (sig == SIGTRAP) {
        unsigned long pc = (unsigned long)uc->uc_mcontext.pc;
        for (size_t s = 0; s < g_sites_n; s++) {
            if ((unsigned long)g_sites[s].addr != pc) {
                continue;
            }
            if (g_sites[s].imm == 0x02) {
                /* svcSetMemoryPermission(addr, size, perm); the
                 * Horizon perm bits are 1=read, 2=write, 4=execute.
                 * Answer it with the host mprotect on the guest's own
                 * mapping, report success in x0, step over the BRK
                 * and resume the guest where it stopped. */
                unsigned long a =
                        (unsigned long)uc->uc_mcontext.regs[0];
                unsigned long sz =
                        (unsigned long)uc->uc_mcontext.regs[1];
                unsigned long pm =
                        (unsigned long)uc->uc_mcontext.regs[2];
                int prot = 0;
                if (pm & 1) { prot |= PROT_READ; }
                if (pm & 2) { prot |= PROT_WRITE; }
                if (pm & 4) { prot |= PROT_EXEC; }
                if (sz == 0 ||
                    mprotect((void *)a, (size_t)sz, prot) == 0) {
                    uc->uc_mcontext.regs[0] = 0;
                    uc->uc_mcontext.pc = pc + 4;
                    g_svc_answered[0x02]++;
                    emu_cycle_reset();
                    return;
                }
            } else if (g_sites[s].imm == 0x03) {
                /* svcSetMemoryAttribute(addr, size, mask, value):
                 * Horizon kernel bookkeeping (the S5h phone test hit
                 * it with mask=value=0x10, PermissionLocked, on the
                 * RELRO region right after SVC 0x02). The host has no
                 * equivalent state to keep, so the honest answer is
                 * success with no action. */
                uc->uc_mcontext.regs[0] = 0;
                uc->uc_mcontext.pc = pc + 4;
                g_svc_answered[0x03]++;
                emu_cycle_reset();
                return;
            }
            break;
        }
    }
    g_trap_sig = sig;
    g_trap_pc = (unsigned long)uc->uc_mcontext.pc;
    g_trap_addr = (unsigned long)info->si_addr;
    for (int i = 0; i < 9; i++) {
        g_trap_regs[i] = (unsigned long)uc->uc_mcontext.regs[i];
    }
    g_trap_sp = (unsigned long)uc->uc_mcontext.sp;
    g_trap_lr = (unsigned long)uc->uc_mcontext.regs[30];
    g_trap_set = 1;
    siglongjmp(g_jmp, 1);
}

struct exec_job {
    struct link_mod *mods;
    char *out;
    size_t cap;
    volatile int done;
    volatile int abandoned;
};

static void exec_line(struct exec_job *job, const char *fmt, ...) {
    if (job->abandoned) {
        return;
    }
    size_t used = strlen(job->out);
    if (used >= job->cap) {
        return;
    }
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(job->out + used, job->cap - used, fmt, ap);
    va_end(ap);
}

static const char *module_of(struct link_mod *mods, unsigned long pc,
                             unsigned long *off_out) {
    for (int i = 0; i < 3; i++) {
        unsigned long b = (unsigned long)mods[i].base;
        if (pc >= b && pc < b + mods[i].span) {
            *off_out = pc - b;
            return mods[i].label;
        }
    }
    return NULL;
}

static void *exec_thread_main(void *arg) {
    struct exec_job *job = (struct exec_job *)arg;
    struct link_mod *mods = job->mods;
    guest_tls_setup();
    static unsigned char altstack_mem[65536];
    stack_t ss;
    ss.ss_sp = altstack_mem;
    ss.ss_size = sizeof(altstack_mem);
    ss.ss_flags = 0;
    sigaltstack(&ss, NULL);
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_sigaction = trap_handler;
    sa.sa_flags = SA_SIGINFO | SA_ONSTACK;
    sigemptyset(&sa.sa_mask);
    const int sigs[5] = {SIGSEGV, SIGILL, SIGTRAP, SIGBUS, SIGABRT};
    for (int i = 0; i < 5; i++) {
        sigaction(sigs[i], &sa, NULL);
    }
    exec_line(job,
              "jalan: rtld dilewati - loader digantikan runtime ini\n");
    const int order[2] = {1, 0}; /* sdk, main */
    int stopped = 0;
    for (int oi = 0; oi < 2 && !stopped; oi++) {
        struct link_mod *m = &mods[order[oi]];
        if (m->init == 0) {
            exec_line(job, "jalan: %s - tidak ada DT_INIT\n", m->label);
            continue;
        }
        unsigned long addr = (unsigned long)m->base +
                             (unsigned long)m->init;
        g_trap_set = 0;
        if (sigsetjmp(g_jmp, 1) == 0) {
            void (*fn)(void) = (void (*)(void))addr;
            g_guest_running = 1;
            fn();
            g_guest_running = 0;
            exec_line(job,
                      "jalan: %s - DT_INIT selesai bersih (init_array "
                      "%ld fungsi dijalankan modul sendiri)\n",
                      m->label, (long)(m->init_arraysz / 8));
        } else {
            g_guest_running = 0;
            unsigned long pc = g_trap_pc;
            unsigned long off = 0;
            const char *where = module_of(mods, pc, &off);
            char where_buf[64];
            if (where != NULL) {
                snprintf(where_buf, sizeof(where_buf), "%s+0x%lx",
                         where, off);
            } else {
                snprintf(where_buf, sizeof(where_buf), "0x%lx", pc);
            }
            if (g_loop_suspected) {
                exec_line(job,
                          "jalan: detektor putaran: pola alamat "
                          "yang sama berulang >1 juta kali - "
                          "dicurigai putaran tak berujung, eksekusi "
                          "dihentikan\n");
            }
            if (g_trap_sig == SIGTRAP) {
                long imm = -1;
                for (size_t s = 0; s < g_sites_n; s++) {
                    if ((unsigned long)g_sites[s].addr == pc) {
                        imm = (long)g_sites[s].imm;
                        break;
                    }
                }
                if (imm >= 0) {
                    exec_line(job,
                              "jalan: %s berhenti di DT_INIT: SVC "
                              "#0x%02lx di %s\n",
                              m->label, imm, where_buf);
                } else {
                    exec_line(job,
                              "jalan: %s berhenti di DT_INIT: BRK di %s\n",
                              m->label, where_buf);
                }
            } else {
                exec_line(job,
                          "jalan: %s berhenti di DT_INIT: sinyal %d, PC "
                          "di %s, alamat 0x%lx\n",
                          m->label, g_trap_sig, where_buf, g_trap_addr);
            }
            exec_line(job,
                      "jalan: register x0=0x%lx x1=0x%lx x2=0x%lx "
                      "x3=0x%lx x4=0x%lx x5=0x%lx x6=0x%lx x7=0x%lx "
                      "x8=0x%lx sp=0x%lx\n",
                      (unsigned long)g_trap_regs[0],
                      (unsigned long)g_trap_regs[1],
                      (unsigned long)g_trap_regs[2],
                      (unsigned long)g_trap_regs[3],
                      (unsigned long)g_trap_regs[4],
                      (unsigned long)g_trap_regs[5],
                      (unsigned long)g_trap_regs[6],
                      (unsigned long)g_trap_regs[7],
                      (unsigned long)g_trap_regs[8],
                      (unsigned long)g_trap_sp);
            {
                unsigned long loff = 0;
                const char *lwhere =
                        module_of(mods, (unsigned long)g_trap_lr,
                                  &loff);
                char lr_buf[64];
                if (lwhere != NULL) {
                    snprintf(lr_buf, sizeof(lr_buf), "%s+0x%lx",
                             lwhere, loff);
                } else {
                    snprintf(lr_buf, sizeof(lr_buf), "0x%lx",
                             (unsigned long)g_trap_lr);
                }
                exec_line(job,
                          "jalan: alamat kembali (LR) di %s\n",
                          lr_buf);
            }
            if (g_trap_sp != 0) {
                const unsigned long *stk =
                        (const unsigned long *)(unsigned long)
                                g_trap_sp;
                char sbuf[256];
                size_t sn = 0;
                int found = 0;
                sbuf[0] = 0;
                for (int i = 0; i < 96 && found < 6; i++) {
                    unsigned long o2 = 0;
                    const char *w2 = module_of(mods, stk[i], &o2);
                    if (w2 != NULL) {
                        sn += (size_t)snprintf(sbuf + sn,
                                sizeof(sbuf) - sn, "%s+0x%lx ",
                                w2, o2);
                        found++;
                    }
                }
                if (found > 0) {
                    exec_line(job, "jalan: tumpukan: %s\n", sbuf);
                }
            }
            stopped = 1;
        }
    }
    for (int id = 0; id < 256; id++) {
        if (g_svc_answered[id] > 0) {
            exec_line(job,
                      "jalan: kernel mini: SVC #0x%02x dijawab %ld "
                      "kali\n",
                      id, (long)g_svc_answered[id]);
        }
    }
    if (g_tls_emu > 0) {
        unsigned long eoff = 0;
        const char *ewhere = module_of(mods,
                (unsigned long)g_tls_emu_first_pc, &eoff);
        exec_line(job,
                  "jalan: kernel mini: TLS: %ld akses dialihkan ke "
                  "blok tamu (pertama di %s+0x%lx)\n",
                  (long)g_tls_emu,
                  ewhere != NULL ? ewhere : "?", eoff);
    }
    if (g_data_emu > 0) {
        unsigned long eoff = 0;
        const char *ewhere = module_of(mods,
                (unsigned long)g_data_emu_first_pc, &eoff);
        exec_line(job,
                  "jalan: kernel mini: data: %ld akses alamat "
                  "mentah dialihkan (pertama di %s+0x%lx)\n",
                  (long)g_data_emu,
                  ewhere != NULL ? ewhere : "?", eoff);
    }
    if (g_jump_emu > 0) {
        exec_line(job,
                  "jalan: kernel mini: lompatan: %ld panggilan "
                  "mentah dialihkan (pertama ke %s+0x%lx)\n",
                  (long)g_jump_emu,
                  g_jump_emu_first_mod >= 0
                          ? mods[g_jump_emu_first_mod].label : "?",
                  (unsigned long)g_jump_emu_first);
    }
    if (!stopped) {
        exec_line(job, "jalan: kedua DT_INIT selesai tanpa jebakan\n");
    }
    job->done = 1;
    return NULL;
}
#endif /* __aarch64__ */


/*
 * S5g: the descriptor fixup — the one loader job S5a–S5f had not done.
 * Right after each module's .dynamic sits a block of pointers the
 * module's DT_INIT consumes (it feeds them to __nnmusl_init_dso and
 * nn::ro::ProtectRelro, and two slots are the init_array begin/end
 * DT_INIT walks itself). The block holds raw link-time offsets BY
 * DESIGN and no RELA/JMPREL entry covers any of its slots (verified:
 * 0 of 28 slots for sdk) — on the console, rtld adds the load base to
 * them before calling DT_INIT. We are rtld, so we do it here: scan
 * from the end of .dynamic, skip leading zero slots, then walk the
 * block adding the base to every value that is a plausible module
 * offset (0x1000 <= v < span). Zero and small (< 0x1000) fields are
 * left alone (the block mixes in small integers and tagged pointers
 * like _DYNAMIC|1, whose pointer part the rule still fixes); the walk
 * stops at the first value that fits none of these shapes and never
 * exceeds 64 slots.
 */
static long fixup_descriptor(struct link_mod *m) {
    unsigned long base = (unsigned long)m->base;
    size_t off = (size_t)m->dyn_end;
    long fixed = 0;
    /* The GOT sits between .dynamic and the block: in the raw image
     * its slots are zero, after the relocation passes they hold
     * absolute addresses. Skip everything that is not a plausible raw
     * offset until the block's first field shows up. */
    int scanned = 0;
    while (scanned < 256 && off + 8 <= m->span) {
        uint64_t v = rd64(m->base + off);
        if (v >= 0x1000 && v < m->span) {
            break;
        }
        off += 8;
        scanned++;
    }
    int walked = 0;
    while (walked < 64 && off + 8 <= m->span) {
        uint64_t v = rd64(m->base + off);
        if (v == 0 || v < 0x1000) {
            off += 8;
            walked++;
            continue;
        }
        if (v < m->span) {
            *(uint64_t *)(m->base + off) = v + base;
            fixed++;
            off += 8;
            walked++;
            continue;
        }
        break;
    }
    return fixed;
}

/*
 * S5j: the init_array contents are raw offsets too. The S5i phone
 * test answered SVC 0x02/0x03, finished ProtectRelro, and then
 * jumped to 0x5b26d0 — verified in the VM to be init_array entry 0
 * of sdk, called by DT_INIT exactly as stored. On the console rtld
 * base-fixes the array before DT_INIT walks it (the same reason
 * these modules carry no R_AARCH64_RELATIVE entries: rtld owns
 * these tables). Same guard as the descriptor pass: only plausible
 * module offsets are fixed, anything else is left untouched.
 */
static long fixup_init_array(struct link_mod *m) {
    if (m->init_array == 0 || m->init_arraysz == 0) {
        return 0;
    }
    unsigned long base = (unsigned long)m->base;
    long fixed = 0;
    size_t n = (size_t)(m->init_arraysz / 8);
    for (size_t i = 0; i < n; i++) {
        unsigned char *slot = m->base + m->init_array + i * 8;
        uint64_t v = rd64(slot);
        if (v >= 0x1000 && v < m->span) {
            wr64(slot, v + base);
            fixed++;
        }
    }
    return fixed;
}

/* Loads and links the three modules, patches SVC sites, runs the inits. */
static int nso_exec_dir(const char *dir, char *out, size_t out_len) {
    out[0] = 0;
    struct link_mod mods[3];
    const char *labels[3] = {"main", "sdk", "rtld"};
    memset(mods, 0, sizeof(mods));
    for (int i = 0; i < 3; i++) {
        mods[i].label = labels[i];
        if (load_link_mod(dir, &mods[i], out, out_len) != 0) {
            for (int j = 0; j < 3; j++) {
                if (mods[j].loaded) munmap(mods[j].base, mods[j].aligned_span);
            }
            return -1;
        }
    }
    for (int i = 0; i < 3; i++) {
        link_apply_local(&mods[i]);
    }
    {
        long linked = 0, unresolved = 0;
        char examples[3][192];
        int n_examples = 0;
        for (int i = 0; i < 3; i++) {
            long l = 0, u = 0;
            link_apply_cross(&mods[i], mods, &l, &u, examples, &n_examples);
            linked += l;
            unresolved += u;
        }
        (void)linked;
        (void)unresolved;
    }
    long sites = 0;
    for (int i = 0; i < 3; i++) {
        sites += patch_svc_sites(&mods[i]);
    }
    long fixed_per[3];
    for (int i = 0; i < 3; i++) {
        fixed_per[i] = fixup_descriptor(&mods[i]);
    }
    long init_fixed_per[3];
    for (int i = 0; i < 3; i++) {
        init_fixed_per[i] = fixup_init_array(&mods[i]);
    }

    size_t used = strlen(out);
    char *w = out + used;
    size_t cap = out_len - used;
    int n = snprintf(w, cap,
                     "jalan: %ld titik SVC dipasangi jebakan di 3 modul\n",
                     sites);
    w += n;
    cap -= (size_t)n;
    for (int i = 0; i < 3; i++) {
        n = snprintf(w, cap,
                     "jalan: deskriptor %s: %ld petunjuk dibetulkan\n",
                     mods[i].label, fixed_per[i]);
        w += n;
        cap -= (size_t)n;
    }
    for (int i = 0; i < 3; i++) {
        n = snprintf(w, cap,
                     "jalan: init_array %s: %ld entri dibetulkan\n",
                     mods[i].label, init_fixed_per[i]);
        w += n;
        cap -= (size_t)n;
    }
#ifdef __aarch64__
    for (int i = 0; i < 3; i++) {
        __builtin___clear_cache(
                (char *)(mods[i].base + mods[i].segs[0].mem_off),
                (char *)(mods[i].base + mods[i].segs[0].mem_off +
                         mods[i].segs[0].decomp_size));
        link_set_perms(&mods[i]);
    }
    for (int i = 0; i < 3; i++) {
        g_mod_base[i] = (unsigned long)mods[i].base;
        g_mod_span[i] = (unsigned long)mods[i].span;
    }
    struct exec_job job;
    job.mods = mods;
    job.out = out;
    job.cap = out_len;
    job.done = 0;
    job.abandoned = 0;
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setstacksize(&attr, 32 * 1024 * 1024);
    pthread_t th;
    if (pthread_create(&th, &attr, exec_thread_main, &job) != 0) {
        snprintf(w, cap, "jalan: thread eksekusi gagal dibuat\n");
        for (int i = 0; i < 3; i++) {
            munmap(mods[i].base, mods[i].aligned_span);
        }
        return -1;
    }
    pthread_attr_destroy(&attr);
    int waited = 0;
    while (!job.done && waited < 600) {
        struct timespec ts;
        ts.tv_sec = 0;
        ts.tv_nsec = 100 * 1000 * 1000;
        nanosleep(&ts, NULL);
        waited++;
    }
    if (!job.done) {
        job.abandoned = 1;
        used = strlen(out);
        used += (size_t)snprintf(out + used, out_len - used,
                        "jalan: snapshot watchdog: TLS %ld, data "
                        "%ld, lompatan %ld kali\n",
                        (long)g_tls_emu, (long)g_data_emu,
                        (long)g_jump_emu);
        if (g_last_act_kind == 1 || g_last_act_kind == 2) {
            unsigned long aoff = 0;
            const char *awhere = module_of(mods,
                    (unsigned long)g_last_act_pc, &aoff);
            used += (size_t)snprintf(out + used, out_len - used,
                            "jalan: snapshot watchdog: aktivitas "
                            "terakhir: %s di %s+0x%lx\n",
                            g_last_act_kind == 1 ? "TLS" : "data",
                            awhere != NULL ? awhere : "?", aoff);
        } else if (g_last_act_kind == 3) {
            unsigned long aoff = 0;
            const char *awhere = module_of(mods,
                    (unsigned long)g_last_act_pc, &aoff);
            used += (size_t)snprintf(out + used, out_len - used,
                            "jalan: snapshot watchdog: aktivitas "
                            "terakhir: lompatan ke %s+0x%lx (dari "
                            "LR %s+0x%lx)\n",
                            g_last_jump_mod >= 0
                                    ? mods[g_last_jump_mod].label
                                    : "?",
                            (unsigned long)g_last_jump_off,
                            awhere != NULL ? awhere : "?", aoff);
        }
        snprintf(out + used, out_len - used,
                 "jalan: waktu habis (60 detik) - thread ditinggalkan, "
                 "peta tidak dilepas\n");
        pthread_detach(th);
        return 0; /* mappings deliberately leaked */
    }
    pthread_join(th, NULL);
    for (int i = 0; i < 3; i++) {
        munmap(mods[i].base, mods[i].aligned_span);
    }
#else
    {
        n = snprintf(w, cap,
                     "jalan: rtld dilewati - loader digantikan runtime "
                     "ini\n");
        w += n;
        cap -= (size_t)n;
        const int order[2] = {1, 0};
        for (int oi = 0; oi < 2; oi++) {
            struct link_mod *m = &mods[order[oi]];
            n = snprintf(w, cap,
                         "jalan: %s - DT_INIT +0x%llx (init_array "
                         "%llu); eksekusi hanya di ARM64\n",
                         m->label, (unsigned long long)m->init,
                         (unsigned long long)(m->init_arraysz / 8));
            w += n;
            cap -= (size_t)n;
        }
    }
    for (int i = 0; i < 3; i++) {
        munmap(mods[i].base, mods[i].aligned_span);
    }
#endif
    return 0;
}

#ifdef NSO_HOST_TEST
int main(int argc, char **argv) {
    if (argc < 2) {
        fprintf(stderr, "usage: nso_test <exefs dir>\n");
        return 2;
    }
    static char report[16384];
    nso_inspect_dir(argv[1], report, sizeof(report));
    fputs(report, stdout);
    nso_map_dir(argv[1], report, sizeof(report));
    fputs(report, stdout);
    nso_reloc_dir(argv[1], report, sizeof(report));
    fputs(report, stdout);
    nso_link_dir(argv[1], report, sizeof(report));
    fputs(report, stdout);
    nso_exec_dir(argv[1], report, sizeof(report));
    fputs(report, stdout);
    return 0;
}
#else
#include <jni.h>

JNIEXPORT jstring JNICALL
Java_io_github_keitaro0104_village_GameActivity_nativeInspectNso(
        JNIEnv *env, jclass clazz, jstring dir) {
    (void)clazz;
    const char *path = (*env)->GetStringUTFChars(env, dir, NULL);
    static char report[8192];
    nso_inspect_dir(path, report, sizeof(report));
    (*env)->ReleaseStringUTFChars(env, dir, path);
    return (*env)->NewStringUTF(env, report);
}

JNIEXPORT jstring JNICALL
Java_io_github_keitaro0104_village_GameActivity_nativeMapNso(
        JNIEnv *env, jclass clazz, jstring dir) {
    (void)clazz;
    const char *path = (*env)->GetStringUTFChars(env, dir, NULL);
    static char report[8192];
    nso_map_dir(path, report, sizeof(report));
    (*env)->ReleaseStringUTFChars(env, dir, path);
    return (*env)->NewStringUTF(env, report);
}

JNIEXPORT jstring JNICALL
Java_io_github_keitaro0104_village_GameActivity_nativeRelocateNso(
        JNIEnv *env, jclass clazz, jstring dir) {
    (void)clazz;
    const char *path = (*env)->GetStringUTFChars(env, dir, NULL);
    static char report[8192];
    nso_reloc_dir(path, report, sizeof(report));
    (*env)->ReleaseStringUTFChars(env, dir, path);
    return (*env)->NewStringUTF(env, report);
}

JNIEXPORT jstring JNICALL
Java_io_github_keitaro0104_village_GameActivity_nativeLinkNso(
        JNIEnv *env, jclass clazz, jstring dir) {
    (void)clazz;
    const char *path = (*env)->GetStringUTFChars(env, dir, NULL);
    static char report[8192];
    nso_link_dir(path, report, sizeof(report));
    (*env)->ReleaseStringUTFChars(env, dir, path);
    return (*env)->NewStringUTF(env, report);
}

JNIEXPORT jstring JNICALL
Java_io_github_keitaro0104_village_GameActivity_nativeExecNso(
        JNIEnv *env, jclass clazz, jstring dir) {
    (void)clazz;
    const char *path = (*env)->GetStringUTFChars(env, dir, NULL);
    static char report[8192];
    nso_exec_dir(path, report, sizeof(report));
    (*env)->ReleaseStringUTFChars(env, dir, path);
    return (*env)->NewStringUTF(env, report);
}
#endif
