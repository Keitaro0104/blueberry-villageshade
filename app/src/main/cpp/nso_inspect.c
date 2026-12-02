/*
 * S5a: the first native step of the runtime - open the game's real NSO
 * files from native code, parse the NSO0 header, decompress the segments
 * (LZ4) and report sizes plus an FNV-1a hash per segment. Nothing is
 * executed yet; this proves the loader's foundation on the device:
 * header layout, build ID, and bit-exact decompression of the owner's
 * own dump. The same file compiles on a PC with -DNSO_HOST_TEST for a
 * test harness, so the decoder is verified against the real files
 * before it ever ships in the APK.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint32_t rd32(const unsigned char *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16)
            | ((uint32_t)p[3] << 24);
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

#ifdef NSO_HOST_TEST
int main(int argc, char **argv) {
    if (argc < 2) {
        fprintf(stderr, "usage: nso_test <exefs dir>\n");
        return 2;
    }
    static char report[8192];
    nso_inspect_dir(argv[1], report, sizeof(report));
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
#endif
