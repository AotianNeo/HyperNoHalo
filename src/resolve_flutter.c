/*
 * HyperNoHalo - Universal libhyper_os_flutter.so symbol & ABI resolver.
 *
 * Reads the ELF Build-ID and decompresses the embedded .gnu_debugdata
 * (XZ/LZMA2) section via public-domain xz-embedded to resolve all hook
 * targets dynamically across HyperOS updates and devices.
 */

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef _WIN32
#include <sys/stat.h>
#include <unistd.h>
#endif

#include "../third_party/xz-embedded/xz.h"
#include "offsets_format.h"

#define EI_NIDENT 16
#define PT_LOAD   1u
#define PT_NOTE   4u
#define SHT_SYMTAB 2u
#define STT_FUNC   2u
#define NT_GNU_BUILD_ID 3u

#define MAX_ELF_SIZE    (128u * 1024u * 1024u)
#define MAX_DBG_SIZE    (64u * 1024u * 1024u)

typedef struct {
    uint8_t  e_ident[EI_NIDENT];
    uint16_t e_type;
    uint16_t e_machine;
    uint32_t e_version;
    uint64_t e_entry;
    uint64_t e_phoff;
    uint64_t e_shoff;
    uint32_t e_flags;
    uint16_t e_ehsize;
    uint16_t e_phentsize;
    uint16_t e_phnum;
    uint16_t e_shentsize;
    uint16_t e_shnum;
    uint16_t e_shstrndx;
} Elf64_Ehdr;

typedef struct {
    uint32_t p_type;
    uint32_t p_flags;
    uint64_t p_offset;
    uint64_t p_vaddr;
    uint64_t p_paddr;
    uint64_t p_filesz;
    uint64_t p_memsz;
    uint64_t p_align;
} Elf64_Phdr;

typedef struct {
    uint32_t sh_name;
    uint32_t sh_type;
    uint64_t sh_flags;
    uint64_t sh_addr;
    uint64_t sh_offset;
    uint64_t sh_size;
    uint32_t sh_link;
    uint32_t sh_info;
    uint64_t sh_addralign;
    uint64_t sh_entsize;
} Elf64_Shdr;

typedef struct {
    uint32_t st_name;
    uint8_t  st_info;
    uint8_t  st_other;
    uint16_t st_shndx;
    uint64_t st_value;
    uint64_t st_size;
} Elf64_Sym;

static const char *kHookNames[HNH_HOOK_COUNT] = {
    "Canvas::drawBloomStroke",
    "DlDispatcherBase::drawBloomStroke",
    "MIHyperMaterialProcessor::RenderBloomOverlay",
    "MiRenderHelper::GenerateBloomStrokeTexture",
    "PlatformConfigurationNativeApi::SetIconLight",
    "SurfaceContext::getIconLight"
};

static uint16_t rd16(const uint8_t *p) { uint16_t v; memcpy(&v, p, 2); return v; }
static uint32_t rd32(const uint8_t *p) { uint32_t v; memcpy(&v, p, 4); return v; }
static uint64_t rd64(const uint8_t *p) { uint64_t v; memcpy(&v, p, 8); return v; }

static int valid_elf64_arm64(const uint8_t *buf, size_t sz) {
    if (sz < sizeof(Elf64_Ehdr)) return 0;
    if (buf[0] != 0x7f || buf[1] != 'E' || buf[2] != 'L' || buf[3] != 'F') return 0;
    if (buf[4] != 2 || buf[5] != 1) return 0; /* ELFCLASS64, ELFDATA2LSB */
    if (rd16(buf + 18) != 183u) return 0;     /* EM_AARCH64 */
    return 1;
}

static uint8_t *read_file_all(const char *path, size_t *out_sz, size_t max_sz) {
    FILE *fp = fopen(path, "rb");
    if (!fp) return NULL;
    if (fseek(fp, 0, SEEK_END) != 0) { fclose(fp); return NULL; }
    long len = ftell(fp);
    if (len <= 0 || (size_t)len > max_sz) { fclose(fp); return NULL; }
    if (fseek(fp, 0, SEEK_SET) != 0) { fclose(fp); return NULL; }
    uint8_t *buf = (uint8_t *)malloc((size_t)len);
    if (!buf) { fclose(fp); return NULL; }
    size_t got = fread(buf, 1, (size_t)len, fp);
    fclose(fp);
    if (got != (size_t)len) { free(buf); return NULL; }
    *out_sz = (size_t)len;
    return buf;
}

static int parse_build_id_from_note(const uint8_t *note, size_t sz, uint8_t *out, uint32_t *out_len) {
    size_t pos = 0;
    while (pos + 12 <= sz) {
        uint32_t namesz = rd32(note + pos);
        uint32_t descsz = rd32(note + pos + 4);
        uint32_t ntype  = rd32(note + pos + 8);
        size_t name_off = pos + 12;
        size_t desc_off = name_off + ((namesz + 3u) & ~3u);
        size_t next_pos = desc_off + ((descsz + 3u) & ~3u);
        if (next_pos > sz || next_pos < pos) break;
        if (ntype == NT_GNU_BUILD_ID && namesz == 4 && descsz > 0 && descsz <= HNH_MAX_BUILD_ID &&
            memcmp(note + name_off, "GNU\0", 4) == 0) {
            memcpy(out, note + desc_off, descsz);
            *out_len = descsz;
            return 1;
        }
        pos = next_pos;
    }
    return 0;
}

static int extract_build_id(const uint8_t *elf, size_t sz, uint8_t *out, uint32_t *out_len) {
    uint64_t phoff = rd64(elf + 32);
    uint16_t phentsz = rd16(elf + 54);
    uint16_t phnum = rd16(elf + 56);
    if (phoff <= sz && phentsz >= sizeof(Elf64_Phdr)) {
        for (uint16_t i = 0; i < phnum; i++) {
            uint64_t off = phoff + (uint64_t)i * phentsz;
            if (off + sizeof(Elf64_Phdr) > sz) break;
            const uint8_t *ph = elf + off;
            if (rd32(ph) != PT_NOTE) continue;
            uint64_t p_offset = rd64(ph + 8);
            uint64_t p_filesz = rd64(ph + 32);
            if (p_offset <= sz && p_filesz <= sz - p_offset) {
                if (parse_build_id_from_note(elf + p_offset, (size_t)p_filesz, out, out_len)) {
                    return 1;
                }
            }
        }
    }
    return 0;
}

static int va_to_file_off(const uint8_t *elf, size_t sz, uint64_t va, size_t need, size_t *out_off) {
    uint64_t shoff = rd64(elf + 40);
    uint16_t shentsz = rd16(elf + 58);
    uint16_t shnum = rd16(elf + 60);
    if (shoff <= sz && shentsz >= sizeof(Elf64_Shdr)) {
        for (uint16_t i = 0; i < shnum; i++) {
            uint64_t off = shoff + (uint64_t)i * shentsz;
            if (off + sizeof(Elf64_Shdr) > sz) break;
            const uint8_t *sh = elf + off;
            uint32_t sh_type = rd32(sh + 4);
            uint64_t sh_addr = rd64(sh + 16);
            uint64_t sh_offset = rd64(sh + 24);
            uint64_t sh_size = rd64(sh + 32);
            if (sh_type == 8u /* SHT_NOBITS */ || sh_addr == 0) continue;
            if (va >= sh_addr && va - sh_addr < sh_size) {
                uint64_t delta = va - sh_addr;
                if (delta + need <= sh_size && sh_offset + delta + need <= sz) {
                    *out_off = (size_t)(sh_offset + delta);
                    return 1;
                }
            }
        }
    }
    uint64_t phoff = rd64(elf + 32);
    uint16_t phentsz = rd16(elf + 54);
    uint16_t phnum = rd16(elf + 56);
    if (phoff <= sz && phentsz >= sizeof(Elf64_Phdr)) {
        for (uint16_t i = 0; i < phnum; i++) {
            uint64_t off = phoff + (uint64_t)i * phentsz;
            if (off + sizeof(Elf64_Phdr) > sz) break;
            const uint8_t *ph = elf + off;
            if (rd32(ph) != PT_LOAD) continue;
            uint64_t p_offset = rd64(ph + 8);
            uint64_t p_vaddr = rd64(ph + 16);
            uint64_t p_filesz = rd64(ph + 32);
            if (va >= p_vaddr && va - p_vaddr < p_filesz) {
                uint64_t delta = va - p_vaddr;
                if (delta + need <= p_filesz && p_offset + delta + need <= sz) {
                    *out_off = (size_t)(p_offset + delta);
                    return 1;
                }
            }
        }
    }
    return 0;
}

static int find_section(const uint8_t *elf, size_t sz, const char *name,
                        uint64_t *out_off, uint64_t *out_sz) {
    uint64_t shoff = rd64(elf + 40);
    uint16_t shentsz = rd16(elf + 58);
    uint16_t shnum = rd16(elf + 60);
    uint16_t shstrndx = rd16(elf + 62);
    if (shoff > sz || shentsz < sizeof(Elf64_Shdr) || shstrndx >= shnum) return 0;
    uint64_t str_hdr = shoff + (uint64_t)shstrndx * shentsz;
    if (str_hdr + sizeof(Elf64_Shdr) > sz) return 0;
    uint64_t shstr_off = rd64(elf + str_hdr + 24);
    uint64_t shstr_sz = rd64(elf + str_hdr + 32);
    if (shstr_off > sz || shstr_sz > sz - shstr_off) return 0;

    for (uint16_t i = 0; i < shnum; i++) {
        uint64_t off = shoff + (uint64_t)i * shentsz;
        if (off + sizeof(Elf64_Shdr) > sz) break;
        uint32_t nm = rd32(elf + off);
        if (nm >= shstr_sz) continue;
        const char *sn = (const char *)(elf + shstr_off + nm);
        size_t max_len = (size_t)(shstr_sz - nm);
        if (strncmp(sn, name, max_len) == 0) {
            uint64_t so = rd64(elf + off + 24);
            uint64_t ss = rd64(elf + off + 32);
            if (so <= sz && ss <= sz - so) {
                *out_off = so;
                *out_sz = ss;
                return 1;
            }
        }
    }
    return 0;
}

static uint8_t *decompress_xz(const uint8_t *in, size_t in_sz, size_t *out_sz) {
    xz_crc32_init();
    xz_crc64_init();
    struct xz_dec *dec = xz_dec_init(XZ_DYNALLOC, 1u << 26);
    if (!dec) return NULL;

    size_t cap = 4u * 1024u * 1024u;
    uint8_t *out = (uint8_t *)malloc(cap);
    if (!out) { xz_dec_end(dec); return NULL; }

    struct xz_buf b;
    b.in = in;
    b.in_pos = 0;
    b.in_size = in_sz;
    b.out = out;
    b.out_pos = 0;
    b.out_size = cap;

    for (;;) {
        enum xz_ret ret = xz_dec_run(dec, &b);
        if (ret == XZ_STREAM_END) {
            *out_sz = b.out_pos;
            xz_dec_end(dec);
            return out;
        }
        if (ret != XZ_OK) {
            break;
        }
        if (b.out_pos == b.out_size) {
            if (cap >= MAX_DBG_SIZE) break;
            size_t new_cap = cap * 2u;
            if (new_cap > MAX_DBG_SIZE) new_cap = MAX_DBG_SIZE;
            uint8_t *grown = (uint8_t *)realloc(out, new_cap);
            if (!grown) break;
            out = grown;
            cap = new_cap;
            b.out = out;
            b.out_size = cap;
        } else if (b.in_pos == b.in_size) {
            break;
        }
    }

    free(out);
    xz_dec_end(dec);
    return NULL;
}

static int is_arm64_pc_relative(uint32_t w) {
    if ((w & 0x1f000000u) == 0x10000000u) return 1; /* ADR / ADRP */
    if ((w & 0x7c000000u) == 0x14000000u) return 1; /* B / BL */
    if ((w & 0xff000010u) == 0x54000000u) return 1; /* B.cond */
    if ((w & 0x7e000000u) == 0x34000000u) return 1; /* CBZ / CBNZ */
    if ((w & 0x7e000000u) == 0x36000000u) return 1; /* TBZ / TBNZ */
    if ((w & 0x3b000000u) == 0x18000000u) return 1; /* LDR (literal) */
    return 0;
}

/*
 * Verify MiRenderHelper::GenerateBloomStrokeTexture writes std::shared_ptr<Texture>
 * through x0 (out-param): check that x0 is moved to a register xR in the prologue
 * and the body clears [xR] with `stp xzr, xzr, [xR]`.
 */
static int verify_gen_bloom_stroke_abi(const uint8_t *code, size_t sz) {
    if (sz < 32) return 0;
    size_t words = sz / 4u;
    size_t scan_prolog = words < 24u ? words : 24u;
    uint32_t x0_regs = 1u; /* bit 0 = x0 itself */
    for (size_t i = 0; i < scan_prolog; i++) {
        uint32_t w = rd32(code + i * 4u);
        /* mov xD, x0 == ORR xD, xzr, x0 == 0xaa0003e0 | xD */
        if ((w & 0xffffffe0u) == 0xaa0003e0u) {
            uint32_t rd = w & 31u;
            if (rd < 29u) x0_regs |= (1u << rd);
        }
    }
    for (size_t i = 0; i < words; i++) {
        uint32_t w = rd32(code + i * 4u);
        /* stp xzr, xzr, [xR] == 0xa9007c1f | (R << 5) */
        if ((w & 0xfffffc1fu) == 0xa9007c1fu) {
            uint32_t rn = (w >> 5) & 31u;
            if (rn < 29u && (x0_regs & (1u << rn))) return 1;
        }
    }
    return 0;
}

static int verify_has_ret(const uint8_t *code, size_t sz) {
    size_t words = sz / 4u;
    for (size_t i = 0; i < words; i++) {
        if (rd32(code + i * 4u) == 0xd65f03c0u) return 1;
    }
    return 0;
}

static int match_hook_symbol(const char *nm) {
    if (!nm || !nm[0]) return -1;
    if (strstr(nm, "3$_") != NULL) return -1; /* skip internal lambda functors */

    if (strstr(nm, "FfiDispatcher") && strstr(nm, "Canvas") && strstr(nm, "drawBloomStroke")) {
        return HNH_HOOK_CANVAS_DRAW_BLOOM;
    }
    if (strstr(nm, "DlDispatcherBase") && strstr(nm, "drawBloomStroke")) {
        return HNH_HOOK_DLDISP_DRAW_BLOOM;
    }
    if (strstr(nm, "MIHyperMaterialProcessor") && strstr(nm, "RenderBloomOverlay")) {
        return HNH_HOOK_RENDER_BLOOM_OVERLAY;
    }
    if (strstr(nm, "MiRenderHelper") && strstr(nm, "GenerateBloomStrokeTexture")) {
        return HNH_HOOK_GEN_BLOOM_STROKE_TEX;
    }
    if (strstr(nm, "FfiDispatcher") && strstr(nm, "PlatformConfigurationNativeApi") && strstr(nm, "SetIconLight")) {
        return HNH_HOOK_SET_ICON_LIGHT_FFI;
    }
    if ((strstr(nm, "SurfaceContextVK") || strstr(nm, "SurfaceContextGLES")) && strstr(nm, "getIconLight")) {
        return HNH_HOOK_GET_ICON_LIGHT;
    }
    return -1;
}

static int read_cached_build_id(const char *cache_path, uint8_t *out_bid, uint32_t *out_len,
                                hnh_offsets_cache_t *out_cache) {
    size_t sz = 0;
    uint8_t *buf = read_file_all(cache_path, &sz, sizeof(hnh_offsets_cache_t) + 64u);
    if (!buf) return 0;
    int ok = 0;
    if (sz == sizeof(hnh_offsets_cache_t)) {
        const hnh_offsets_cache_t *c = (const hnh_offsets_cache_t *)buf;
        if (c->magic == HNH_CACHE_MAGIC &&
            c->version == HNH_CACHE_VERSION &&
            c->hook_count == HNH_HOOK_COUNT &&
            c->build_id_len > 0 && c->build_id_len <= HNH_MAX_BUILD_ID) {
            memcpy(out_bid, c->build_id, c->build_id_len);
            *out_len = c->build_id_len;
            if (out_cache) memcpy(out_cache, c, sizeof(*out_cache));
            ok = 1;
        }
    }
    free(buf);
    return ok;
}

static int write_cache_atomic(const char *path, const hnh_offsets_cache_t *cache) {
    size_t plen = strlen(path);
    char *tmp = (char *)malloc(plen + 8u);
    if (!tmp) return 0;
    snprintf(tmp, plen + 8u, "%s.tmp", path);
    FILE *fp = fopen(tmp, "wb");
    if (!fp) { free(tmp); return 0; }
    size_t wr = fwrite(cache, 1, sizeof(*cache), fp);
    int ferr = fflush(fp);
    int cerr = fclose(fp);
    if (wr != sizeof(*cache) || ferr != 0 || cerr != 0) {
        remove(tmp);
        free(tmp);
        return 0;
    }
#ifndef _WIN32
    chmod(tmp, 0644);
#else
    remove(path);
#endif
    int rerr = rename(tmp, path);
    free(tmp);
    return rerr == 0;
}

static void print_build_id(const uint8_t *bid, uint32_t len) {
    for (uint32_t i = 0; i < len; i++) printf("%02x", bid[i]);
}

int main(int argc, char **argv) {
    const char *so_path = NULL;
    const char *out_path = NULL;
    int check_cache = 0;
    int force = 0;

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-o") == 0 && i + 1 < argc) {
            out_path = argv[++i];
        } else if (strcmp(argv[i], "--check-cache") == 0) {
            check_cache = 1;
        } else if (strcmp(argv[i], "--force") == 0) {
            force = 1;
        } else if (strcmp(argv[i], "-h") == 0 || strcmp(argv[i], "--help") == 0) {
            printf("Usage: %s <libhyper_os_flutter.so> [-o offsets.bin] [--check-cache] [--force]\n", argv[0]);
            return 0;
        } else if (!so_path) {
            so_path = argv[i];
        } else {
            fprintf(stderr, "Unknown argument: %s\n", argv[i]);
            return 1;
        }
    }

    if (!so_path) {
        fprintf(stderr, "Usage: %s <libhyper_os_flutter.so> [-o offsets.bin] [--check-cache] [--force]\n", argv[0]);
        return 1;
    }

    size_t elf_sz = 0;
    uint8_t *elf = read_file_all(so_path, &elf_sz, MAX_ELF_SIZE);
    if (!elf || !valid_elf64_arm64(elf, elf_sz)) {
        fprintf(stderr, "ERROR: invalid or unreadable ARM64 ELF64: %s\n", so_path);
        free(elf);
        return 2;
    }

    hnh_offsets_cache_t cache;
    memset(&cache, 0, sizeof(cache));
    cache.magic = HNH_CACHE_MAGIC;
    cache.version = HNH_CACHE_VERSION;
    cache.hook_count = HNH_HOOK_COUNT;

    if (!extract_build_id(elf, elf_sz, cache.build_id, &cache.build_id_len)) {
        fprintf(stderr, "ERROR: ELF Build-ID not found in %s\n", so_path);
        free(elf);
        return 2;
    }

    if (out_path && check_cache && !force) {
        uint8_t cbid[HNH_MAX_BUILD_ID];
        uint32_t clen = 0;
        if (read_cached_build_id(out_path, cbid, &clen, NULL) &&
            clen == cache.build_id_len && memcmp(cbid, cache.build_id, clen) == 0) {
            printf("CACHE_HIT build_id=");
            print_build_id(cache.build_id, cache.build_id_len);
            printf("\n");
            free(elf);
            return 0;
        }
    }

    uint64_t dbg_off = 0, dbg_sz = 0;
    if (!find_section(elf, elf_sz, ".gnu_debugdata", &dbg_off, &dbg_sz) || dbg_sz == 0) {
        fprintf(stderr, "ERROR: .gnu_debugdata section missing in %s\n", so_path);
        free(elf);
        return 3;
    }

    size_t mini_sz = 0;
    uint8_t *mini = decompress_xz(elf + dbg_off, (size_t)dbg_sz, &mini_sz);
    if (!mini || !valid_elf64_arm64(mini, mini_sz)) {
        fprintf(stderr, "ERROR: failed to decompress .gnu_debugdata (xz len=%llu)\n",
                (unsigned long long)dbg_sz);
        free(mini);
        free(elf);
        return 3;
    }

    uint64_t shoff = rd64(mini + 40);
    uint16_t shentsz = rd16(mini + 58);
    uint16_t shnum = rd16(mini + 60);
    if (shoff > mini_sz || shentsz < sizeof(Elf64_Shdr)) {
        fprintf(stderr, "ERROR: corrupt mini ELF section table\n");
        free(mini);
        free(elf);
        return 3;
    }

    int found_symtab = 0;
    for (uint16_t i = 0; i < shnum; i++) {
        uint64_t off = shoff + (uint64_t)i * shentsz;
        if (off + sizeof(Elf64_Shdr) > mini_sz) break;
        const uint8_t *sh = mini + off;
        if (rd32(sh + 4) != SHT_SYMTAB) continue;
        uint64_t sym_off = rd64(sh + 24);
        uint64_t sym_sz = rd64(sh + 32);
        uint32_t str_idx = rd32(sh + 40);
        uint64_t sym_ent = rd64(sh + 56);
        if (sym_ent < sizeof(Elf64_Sym)) sym_ent = sizeof(Elf64_Sym);
        if (str_idx >= shnum || sym_off > mini_sz || sym_sz > mini_sz - sym_off) continue;

        const uint8_t *str_sh = mini + shoff + (uint64_t)str_idx * shentsz;
        uint64_t str_off = rd64(str_sh + 24);
        uint64_t str_sz = rd64(str_sh + 32);
        if (str_off > mini_sz || str_sz > mini_sz - str_off) continue;

        found_symtab = 1;
        for (uint64_t so = 0; so + sizeof(Elf64_Sym) <= sym_sz; so += sym_ent) {
            const uint8_t *sy = mini + sym_off + so;
            uint32_t st_name = rd32(sy);
            uint8_t  st_info = sy[4];
            uint16_t st_shndx = rd16(sy + 6);
            uint64_t st_val = rd64(sy + 8);
            uint64_t st_size = rd64(sy + 16);
            if (st_val == 0 || st_shndx == 0 || (st_info & 0xfu) != STT_FUNC) continue;
            if (st_name >= str_sz) continue;
            const char *name = (const char *)(mini + str_off + st_name);
            int id = match_hook_symbol(name);
            if (id < 0 || id >= HNH_HOOK_COUNT) continue;
            if (cache.hooks[id].flags & HNH_FLAG_VALID) continue;

            if (st_size < 12u) continue;
            size_t file_off = 0;
            size_t check_len = st_size < 16u ? 12u : (size_t)st_size;
            if (check_len > 65536u) check_len = 65536u;
            if (!va_to_file_off(elf, elf_sz, st_val, check_len, &file_off)) continue;

            const uint8_t *code = elf + file_off;
            int abi_ok = 1;
            if (id == HNH_HOOK_GEN_BLOOM_STROKE_TEX) {
                abi_ok = verify_gen_bloom_stroke_abi(code, check_len);
            } else if (id == HNH_HOOK_GET_ICON_LIGHT) {
                abi_ok = !is_arm64_pc_relative(rd32(code)) &&
                         !is_arm64_pc_relative(rd32(code + 4)) &&
                         !is_arm64_pc_relative(rd32(code + 8));
            } else if (id == HNH_HOOK_RENDER_BLOOM_OVERLAY) {
                abi_ok = (st_size >= 16u) && verify_has_ret(code, check_len);
            } else {
                abi_ok = (st_size >= 16u);
            }

            if (!abi_ok) {
                fprintf(stderr, "WARN: ABI guard skipped %s @ 0x%llx (sz=%llu)\n",
                        kHookNames[id], (unsigned long long)st_val, (unsigned long long)st_size);
                continue;
            }

            cache.hooks[id].rva = st_val;
            cache.hooks[id].prologue0 = rd32(code);
            cache.hooks[id].prologue1 = rd32(code + 4);
            cache.hooks[id].size = (uint32_t)(st_size > 0xffffffffu ? 0xffffffffu : st_size);
            cache.hooks[id].flags = HNH_FLAG_VALID | HNH_FLAG_ABI_CHECKED;
        }
        break;
    }

    free(mini);
    free(elf);

    if (!found_symtab) {
        fprintf(stderr, "ERROR: no .symtab found inside .gnu_debugdata\n");
        return 3;
    }

    int valid_count = 0;
    printf("build_id=");
    print_build_id(cache.build_id, cache.build_id_len);
    printf(" mini_elf=%zu\n", mini_sz);
    for (int i = 0; i < HNH_HOOK_COUNT; i++) {
        if (cache.hooks[i].flags & HNH_FLAG_VALID) {
            valid_count++;
            printf("  [OK] %-44s rva=0x%llx sz=%u p=%08x/%08x\n",
                   kHookNames[i],
                   (unsigned long long)cache.hooks[i].rva,
                   cache.hooks[i].size,
                   cache.hooks[i].prologue0,
                   cache.hooks[i].prologue1);
        } else {
            printf("  [--] %-44s (not resolved / skipped by ABI guard)\n", kHookNames[i]);
        }
    }

    if (valid_count == 0) {
        fprintf(stderr, "ERROR: 0 Flutter hooks resolved\n");
        return 4;
    }

    if (out_path) {
        if (!write_cache_atomic(out_path, &cache)) {
            fprintf(stderr, "ERROR: failed to write cache %s\n", out_path);
            return 5;
        }
        printf("WROTE %s (%d/%d hooks valid)\n", out_path, valid_count, HNH_HOOK_COUNT);
    }

    return 0;
}
