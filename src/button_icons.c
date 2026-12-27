/*
 * button_icons.c -- Runtime visual button icon swapper (A<->B, X<->Y) and
 * procedural Nintendo Switch L/R shoulder icons for Def Jam: Fight for NY.
 *
 * Reads original 32x32 button textures at startup from the user's own game
 * files (no copyrighted art is stored in source):
 *   - screens/screens.viv -> screens/feloader.big  (FE menus, normal + highlight)
 *   - screens/screens.viv -> screens/story/gym.big (Gym/Story menus, normal + highlight)
 *   - screens/screens.viv -> screens/story/trophies.big (Menu L/R icons, normal + highlight)
 *   - assets/misc.viv     -> pause.xsh             (In-game pause menu A/B/X/Y)
 *   - assets/misc.viv     -> hudTutor.xsh          (In-game tutorial HUD A/B/X/Y + L/R)
 *   - assets/misc.viv     -> popups.xsh            (In-game popups A/B/X/Y)
 */
#include "button_icons.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Provided by xinput_nx.c (weak fallbacks for non-Switch builds). */
__attribute__((weak)) int xbox_nx_get_swap_ab(void) { return 0; }
__attribute__((weak)) int xbox_nx_get_swap_xy(void) { return 0; }

/* ── FNV-1a 64-bit hash ──────────────────────────────────────────────── */
static uint64_t fnv1a_64(const uint8_t *data, size_t len)
{
    uint64_t h = 14695981039346656037ULL;
    for (size_t i = 0; i < len; i++) {
        h ^= (uint64_t)data[i];
        h *= 1099511628211ULL;
    }
    return h;
}

static uint64_t hash_tex(uint32_t color, const uint8_t *raw_data, const uint8_t *pal_bgra)
{
    uint64_t h = fnv1a_64(raw_data, 1024u);
    h ^= (uint64_t)color * 0x9E3779B97F4A7C15ULL;
    if (color == 0x0Bu && pal_bgra) {
        uint64_t ph = fnv1a_64(pal_bgra, 1024u);
        h ^= ph * 0xBF58476D1CE4E5B9ULL;
    }
    return h;
}

/* ── Icon entry table ────────────────────────────────────────────────── */
typedef enum {
    BTN_KIND_NONE = 0,
    BTN_KIND_SWAP_AB,   /* Active when swap_ab != 0 */
    BTN_KIND_SWAP_XY,   /* Active when swap_xy != 0 */
    BTN_KIND_ALWAYS,    /* Always active on Switch (L / R icons) */
} BtnKind;

#define MAX_BTN_ENTRIES 48

typedef struct {
    uint64_t hash;
    uint32_t color;
    BtnKind  kind;
    uint8_t  rgba[32 * 32 * 4];
} BtnEntry;

static BtnEntry s_entries[MAX_BTN_ENTRIES];
static int      s_entry_count = 0;
static int      s_initialized = 0;

static void add_entry(uint64_t hash, uint32_t color, BtnKind kind, const uint8_t rgba[32 * 32 * 4])
{
    if (s_entry_count >= MAX_BTN_ENTRIES || hash == 0)
        return;
    /* Deduplicate */
    for (int i = 0; i < s_entry_count; i++) {
        if (s_entries[i].hash == hash && s_entries[i].color == color)
            return;
    }
    BtnEntry *e = &s_entries[s_entry_count++];
    e->hash = hash;
    e->color = color;
    e->kind = kind;
    memcpy(e->rgba, rgba, 32 * 32 * 4);
}

/* ── Texture decoders (32x32 DXT3 / DXT5 / PAL8-swizzled -> RGBA8) ───── */
static void decode_dxt_32x32(const uint8_t *src, int is_dxt5, uint8_t out_rgba[32 * 32 * 4])
{
    uint32_t *out = (uint32_t *)out_rgba;
    for (uint32_t by = 0; by < 8u; by++) {
        for (uint32_t bx = 0; bx < 8u; bx++) {
            const uint8_t *blk = src + (by * 8u + bx) * 16u;
            uint8_t alphas[8];
            uint64_t abits = 0;
            if (is_dxt5) {
                uint8_t a0 = blk[0], a1 = blk[1];
                alphas[0] = a0;
                alphas[1] = a1;
                if (a0 > a1) {
                    for (int k = 1; k <= 6; k++)
                        alphas[k + 1] = (uint8_t)(((7 - k) * a0 + k * a1) / 7);
                } else {
                    for (int k = 1; k <= 4; k++)
                        alphas[k + 1] = (uint8_t)(((5 - k) * a0 + k * a1) / 5);
                    alphas[6] = 0;
                    alphas[7] = 255;
                }
                for (int k = 0; k < 6; k++)
                    abits |= ((uint64_t)blk[2 + k]) << (k * 8);
            }
            uint16_t c0 = (uint16_t)(blk[8] | (blk[9] << 8));
            uint16_t c1 = (uint16_t)(blk[10] | (blk[11] << 8));
            uint32_t r0 = ((c0 >> 11) & 31u) * 255u / 31u;
            uint32_t g0 = ((c0 >> 5) & 63u) * 255u / 63u;
            uint32_t b0 = (c0 & 31u) * 255u / 31u;
            uint32_t r1 = ((c1 >> 11) & 31u) * 255u / 31u;
            uint32_t g1 = ((c1 >> 5) & 63u) * 255u / 63u;
            uint32_t b1 = (c1 & 31u) * 255u / 31u;
            uint32_t pal[4];
            pal[0] = r0 | (g0 << 8) | (b0 << 16);
            pal[1] = r1 | (g1 << 8) | (b1 << 16);
            pal[2] = ((2u * r0 + r1) / 3u) | (((2u * g0 + g1) / 3u) << 8) | (((2u * b0 + b1) / 3u) << 16);
            pal[3] = ((r0 + 2u * r1) / 3u) | (((g0 + 2u * g1) / 3u) << 8) | (((b0 + 2u * b1) / 3u) << 16);
            for (uint32_t py = 0; py < 4u; py++) {
                uint16_t ar = (uint16_t)(blk[py * 2u] | (blk[py * 2u + 1u] << 8));
                uint8_t ir = blk[12u + py];
                uint32_t *dst = out + (by * 4u + py) * 32u + bx * 4u;
                for (uint32_t px = 0; px < 4u; px++) {
                    uint32_t a8;
                    if (is_dxt5) {
                        uint32_t ai = (uint32_t)((abits >> ((py * 4u + px) * 3u)) & 7u);
                        a8 = alphas[ai];
                    } else {
                        uint32_t a4 = (ar >> (px * 4u)) & 0xFu;
                        a8 = a4 | (a4 << 4);
                    }
                    dst[px] = pal[(ir >> (px * 2u)) & 3u] | (a8 << 24);
                }
            }
        }
    }
}

static void decode_pal8_swizzled_32x32(const uint8_t *swz_idx, const uint8_t *pal_bgra,
                                       uint8_t out_rgba[32 * 32 * 4])
{
    uint32_t pal[256];
    for (uint32_t i = 0; i < 256u; i++) {
        uint32_t b = pal_bgra[i * 4 + 0];
        uint32_t g = pal_bgra[i * 4 + 1];
        uint32_t r = pal_bgra[i * 4 + 2];
        uint32_t a = pal_bgra[i * 4 + 3];
        pal[i] = r | (g << 8) | (b << 16) | (a << 24);
    }
    uint32_t *out = (uint32_t *)out_rgba;
    for (uint32_t y = 0; y < 32u; y++) {
        for (uint32_t x = 0; x < 32u; x++) {
            uint32_t idx = 0;
            for (uint32_t bit = 0; bit < 5u; bit++) {
                idx |= ((x >> bit) & 1u) << (bit * 2u);
                idx |= ((y >> bit) & 1u) << (bit * 2u + 1u);
            }
            out[y * 32u + x] = pal[swz_idx[idx]];
        }
    }
}

/* ── Procedural Nintendo Switch L / R bumper icon rasterizer ─────────── */
static float clamp01(float v)
{
    if (v < 0.0f) return 0.0f;
    if (v > 1.0f) return 1.0f;
    return v;
}

/* Signed distance to a rounded rectangle centered at (cx, cy) with half-extents
 * (hx, hy) and per-corner radii: r_tl, r_tr, r_bl, r_br. */
static float sd_asymmetric_rrect(float px, float py, float cx, float cy,
                                 float hx, float hy,
                                 float r_tl, float r_tr, float r_bl, float r_br)
{
    float dx = px - cx;
    float dy = py - cy;
    float r = (dy < 0.0f) ? ((dx < 0.0f) ? r_tl : r_tr)
                          : ((dx < 0.0f) ? r_bl : r_br);
    float qx = fabsf(dx) - (hx - r);
    float qy = fabsf(dy) - (hy - r);
    float ox = (qx > 0.0f) ? qx : 0.0f;
    float oy = (qy > 0.0f) ? qy : 0.0f;
    float inside = (qx > qy) ? qx : qy;
    if (inside > 0.0f) inside = 0.0f;
    return sqrtf(ox * ox + oy * oy) + inside - r;
}

static inline void blend_pixel(uint8_t *rgba, int x, int y,
                               uint8_t r, uint8_t g, uint8_t b, float a)
{
    if (x < 0 || x >= 32 || y < 0 || y >= 32 || a <= 0.0f) return;
    a = clamp01(a);
    uint8_t *p = rgba + (y * 32 + x) * 4;
    float da = p[3] / 255.0f;
    float oa = a + da * (1.0f - a);
    if (oa <= 0.0001f) { p[0] = p[1] = p[2] = p[3] = 0; return; }
    float wr = (r * a + p[0] * da * (1.0f - a)) / oa;
    float wg = (g * a + p[1] * da * (1.0f - a)) / oa;
    float wb = (b * a + p[2] * da * (1.0f - a)) / oa;
    p[0] = (uint8_t)(wr + 0.5f);
    p[1] = (uint8_t)(wg + 0.5f);
    p[2] = (uint8_t)(wb + 0.5f);
    p[3] = (uint8_t)(oa * 255.0f + 0.5f);
}

/* Crisp bitmap glyphs for L and R (9x11 for 32x32 full, 5x7 for 18x18 mini). */
static const uint16_t kGlyphL_Big[11] = {
    0x01C0, /* ###...... */
    0x01C0, /* ###...... */
    0x01C0, /* ###...... */
    0x01C0, /* ###...... */
    0x01C0, /* ###...... */
    0x01C0, /* ###...... */
    0x01C0, /* ###...... */
    0x01C0, /* ###...... */
    0x01FF, /* ######### */
    0x01FF, /* ######### */
    0x01FF, /* ######### */
};
static const uint16_t kGlyphR_Big[11] = {
    0x01FC, /* #######.. */
    0x01FE, /* ########  */
    0x01C7, /* ###...### */
    0x01C7, /* ###...### */
    0x01FE, /* ########  */
    0x01FC, /* #######.. */
    0x01DC, /* ###.###.. */
    0x01CE, /* ###..###. */
    0x01C7, /* ###...### */
    0x01C7, /* ###...### */
    0x01C7, /* ###...### */
};
static const uint8_t kGlyphL_Mini[7] = {
    0x18, /* ##... */
    0x18, /* ##... */
    0x18, /* ##... */
    0x18, /* ##... */
    0x18, /* ##... */
    0x1F, /* ##### */
    0x1F, /* ##### */
};
static const uint8_t kGlyphR_Mini[7] = {
    0x1E, /* ####. */
    0x1F, /* ##### */
    0x1B, /* ##.## */
    0x1E, /* ####. */
    0x1C, /* ###.. */
    0x1B, /* ##.## */
    0x1B, /* ##.## */
};

/* Render a Switch-style L or R bumper icon into a 32x32 RGBA8 buffer.
 * mini=0: full 32x32 icon (for hudTutor.xsh)
 * mini=1: top-left 18x18 icon (for trophies.xsh UV region)
 * highlight=1: bright red rim (for selected/pressed menu state) */
static void make_switch_shoulder_icon(uint8_t out_rgba[32 * 32 * 4],
                                      int is_r, int mini, int highlight)
{
    memset(out_rgba, 0, 32 * 32 * 4);
    float cx = mini ? 9.0f : 16.0f;
    float cy = mini ? 8.5f : 16.0f;
    float hx = mini ? 7.8f : 13.5f;
    float hy = mini ? 6.5f : 10.5f;
    /* Classic Nintendo Switch L/R bumper contour: curved outer top shoulder! */
    float r_big = mini ? 5.2f : 9.5f;
    float r_sm  = mini ? 2.2f : 3.5f;
    float r_tl  = is_r ? r_sm  : r_big;
    float r_tr  = is_r ? r_big : r_sm;
    float r_bl  = r_sm;
    float r_br  = r_sm;

    int max_xy = mini ? 19 : 32;
    for (int y = 0; y < max_xy; y++) {
        for (int x = 0; x < max_xy; x++) {
            float px = (float)x + 0.5f;
            float py = (float)y + 0.5f;
            float d = sd_asymmetric_rrect(px, py, cx, cy, hx, hy, r_tl, r_tr, r_bl, r_br);
            if (d > 1.2f) continue;

            /* Smooth alpha edge */
            float alpha = clamp01(0.7f - d);
            /* Vertical gradient from top to bottom inside the bumper */
            float t = clamp01((py - (cy - hy)) / (2.0f * hy));

            uint8_t r, g, b;
            float rim_w = mini ? 1.35f : 1.8f;
            if (d > -rim_w) {
                /* Rim / border */
                if (highlight) {
                    r = 228; g = 34; b = 34;
                } else {
                    float rim_v = 215.0f - t * 65.0f;
                    r = (uint8_t)rim_v;
                    g = (uint8_t)(rim_v + 4.0f);
                    b = (uint8_t)(rim_v + 10.0f);
                }
            } else {
                /* Charcoal Nintendo Switch shoulder body */
                float body = 62.0f - t * 28.0f;
                /* Subtle specular sheen along top curve */
                if (t < 0.25f) body += (0.25f - t) * 48.0f;
                r = (uint8_t)body;
                g = (uint8_t)(body + 3.0f);
                b = (uint8_t)(body + 7.0f);
            }
            blend_pixel(out_rgba, x, y, r, g, b, alpha);
        }
    }

    /* Draw crisp white L or R letter centered in the bumper */
    if (!mini) {
        const uint16_t *glyph = is_r ? kGlyphR_Big : kGlyphL_Big;
        int gx0 = is_r ? 11 : 12;
        int gy0 = 11;
        /* Subtle 1px drop shadow */
        for (int row = 0; row < 11; row++) {
            for (int col = 0; col < 9; col++) {
                if (glyph[row] & (1u << (8 - col))) {
                    blend_pixel(out_rgba, gx0 + col + 1, gy0 + row + 1, 10, 12, 16, 0.75f);
                }
            }
        }
        for (int row = 0; row < 11; row++) {
            for (int col = 0; col < 9; col++) {
                if (glyph[row] & (1u << (8 - col))) {
                    blend_pixel(out_rgba, gx0 + col, gy0 + row, 250, 252, 255, 1.0f);
                }
            }
        }
    } else {
        const uint8_t *glyph = is_r ? kGlyphR_Mini : kGlyphL_Mini;
        int gx0 = 7;
        int gy0 = 5;
        for (int row = 0; row < 7; row++) {
            for (int col = 0; col < 5; col++) {
                if (glyph[row] & (1u << (4 - col))) {
                    blend_pixel(out_rgba, gx0 + col, gy0 + row, 252, 253, 255, 1.0f);
                }
            }
        }
    }
}

/* ── Minimal EA RefPack + BIGF + SHPX reader ─────────────────────────── */
static uint32_t rd_be32(const uint8_t *p)
{
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8)  | (uint32_t)p[3];
}
static uint32_t rd_le32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
static uint16_t rd_le16(const uint8_t *p)
{
    return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}

static uint8_t *refpack_decompress(const uint8_t *in, size_t in_sz, size_t *out_sz)
{
    if (in_sz < 5 || (in[0] & 0x3Eu) != 0x10u || in[1] != 0xFBu) {
        uint8_t *copy = (uint8_t *)malloc(in_sz);
        if (!copy) return NULL;
        memcpy(copy, in, in_sz);
        *out_sz = in_sz;
        return copy;
    }
    size_t pos = 2;
    size_t usize = 0;
    if (in[0] & 0x80u) {
        if (pos + 4 > in_sz) return NULL;
        usize = rd_be32(in + pos);
        pos += 4;
    } else {
        if (pos + 3 > in_sz) return NULL;
        usize = ((size_t)in[pos] << 16) | ((size_t)in[pos + 1] << 8) | (size_t)in[pos + 2];
        pos += 3;
    }
    if (usize == 0 || usize > 16u * 1024u * 1024u)
        return NULL;
    uint8_t *out = (uint8_t *)malloc(usize);
    if (!out) return NULL;
    size_t op = 0;

    while (pos < in_sz) {
        uint8_t b0 = in[pos++];
        size_t plain = 0, copy_len = 0, offset = 0;
        if (b0 < 0x80u) {
            if (pos >= in_sz) break;
            uint8_t b1 = in[pos++];
            plain = b0 & 3u;
            copy_len = ((b0 & 0x1Cu) >> 2) + 3u;
            offset = (((size_t)b0 & 0x60u) << 3) + (size_t)b1 + 1u;
        } else if (b0 < 0xC0u) {
            if (pos + 2 > in_sz) break;
            uint8_t b1 = in[pos++], b2 = in[pos++];
            plain = (b1 >> 6) & 3u;
            copy_len = (b0 & 0x3Fu) + 4u;
            offset = (((size_t)b1 & 0x3Fu) << 8) + (size_t)b2 + 1u;
        } else if (b0 < 0xE0u) {
            if (pos + 3 > in_sz) break;
            uint8_t b1 = in[pos++], b2 = in[pos++], b3 = in[pos++];
            plain = b0 & 3u;
            copy_len = (((size_t)b0 & 0x0Cu) << 6) + (size_t)b3 + 5u;
            offset = (((size_t)b0 & 0x10u) << 12) + ((size_t)b1 << 8) + (size_t)b2 + 1u;
        } else if (b0 < 0xFCu) {
            plain = (((size_t)b0 & 0x1Fu) + 1u) * 4u;
            copy_len = 0;
            offset = 0;
        } else {
            plain = b0 & 3u;
            if (pos + plain <= in_sz && op + plain <= usize) {
                memcpy(out + op, in + pos, plain);
                op += plain;
            }
            break;
        }
        if (pos + plain > in_sz || op + plain > usize) break;
        if (plain) {
            memcpy(out + op, in + pos, plain);
            pos += plain;
            op += plain;
        }
        if (copy_len) {
            if (offset == 0 || offset > op || op + copy_len > usize) break;
            for (size_t k = 0; k < copy_len; k++) {
                out[op] = out[op - offset];
                op++;
            }
        }
    }
    *out_sz = op;
    return out;
}

/* Read a single named entry from an EA BIGF/BIG4 file on disk without loading
 * the whole archive into RAM. */
static uint8_t *big_file_read_entry(FILE *fp, const char *target_name, size_t *out_sz)
{
    uint8_t hdr[16];
    if (fseek(fp, 0, SEEK_SET) != 0 || fread(hdr, 1, 16, fp) != 16)
        return NULL;
    if (memcmp(hdr, "BIGF", 4) != 0 && memcmp(hdr, "BIG4", 4) != 0)
        return NULL;
    uint32_t count = rd_be32(hdr + 8);
    uint32_t dir_end = rd_be32(hdr + 12);
    if (dir_end < 16 || dir_end > 4u * 1024u * 1024u)
        return NULL;
    uint8_t *dir = (uint8_t *)malloc(dir_end - 16u);
    if (!dir) return NULL;
    if (fread(dir, 1, dir_end - 16u, fp) != dir_end - 16u) {
        free(dir);
        return NULL;
    }
    size_t pos = 0;
    size_t dlen = dir_end - 16u;
    uint32_t found_off = 0, found_sz = 0;
    int found = 0;
    for (uint32_t i = 0; i < count && pos + 9 <= dlen; i++) {
        uint32_t eoff = rd_be32(dir + pos);
        uint32_t esz  = rd_be32(dir + pos + 4);
        pos += 8;
        const char *name = (const char *)(dir + pos);
        while (pos < dlen && dir[pos] != 0) pos++;
        if (pos < dlen) pos++;
        if (strcasecmp(name, target_name) == 0) {
            found_off = eoff;
            found_sz = esz;
            found = 1;
            break;
        }
    }
    free(dir);
    if (!found || found_sz == 0 || found_sz > 8u * 1024u * 1024u)
        return NULL;
    uint8_t *raw = (uint8_t *)malloc(found_sz);
    if (!raw) return NULL;
    if (fseek(fp, (long)found_off, SEEK_SET) != 0 || fread(raw, 1, found_sz, fp) != found_sz) {
        free(raw);
        return NULL;
    }
    uint8_t *dec = refpack_decompress(raw, found_sz, out_sz);
    free(raw);
    return dec;
}

/* Find the first .xsh subfile inside an in-memory BIGF buffer. */
static const uint8_t *big_mem_find_xsh(const uint8_t *buf, size_t len, size_t *out_sz)
{
    if (len < 16 || (memcmp(buf, "BIGF", 4) != 0 && memcmp(buf, "BIG4", 4) != 0))
        return NULL;
    uint32_t count = rd_be32(buf + 8);
    size_t pos = 16;
    for (uint32_t i = 0; i < count && pos + 9 <= len; i++) {
        uint32_t eoff = rd_be32(buf + pos);
        uint32_t esz  = rd_be32(buf + pos + 4);
        pos += 8;
        const char *name = (const char *)(buf + pos);
        while (pos < len && buf[pos] != 0) pos++;
        if (pos < len) pos++;
        size_t nlen = strlen(name);
        if (nlen >= 4 && strcasecmp(name + nlen - 4, ".xsh") == 0) {
            if ((size_t)eoff + (size_t)esz <= len) {
                *out_sz = esz;
                return buf + eoff;
            }
        }
    }
    return NULL;
}

typedef struct {
    int            valid;
    uint32_t       color; /* NV2A color format: 0x0F, 0x0E, or 0x0B */
    uint64_t       hash;
    uint8_t        rgba[32 * 32 * 4];
} DecodedShape;

static int extract_shpx_shape_by_index(const uint8_t *xsh, size_t xsh_sz,
                                       uint32_t idx, DecodedShape *out)
{
    memset(out, 0, sizeof(*out));
    if (xsh_sz < 16) return 0;
    if (memcmp(xsh, "SHPX", 4) != 0 && memcmp(xsh, "ShpX", 4) != 0)
        return 0;
    uint32_t num = rd_le32(xsh + 8);
    if (idx >= num || 16u + (idx + 1u) * 8u > xsh_sz)
        return 0;
    uint32_t sh_off = rd_le32(xsh + 20u + idx * 8u);
    if ((size_t)sh_off + 16u + 1024u > xsh_sz)
        return 0;
    uint8_t rt = xsh[sh_off];
    uint16_t w = rd_le16(xsh + sh_off + 4);
    uint16_t h = rd_le16(xsh + sh_off + 6);
    if (w != 32u || h != 32u)
        return 0;

    const uint8_t *raw = xsh + sh_off + 16u;
    if (rt == 0x62u) {
        out->color = 0x0Fu;
        out->hash = hash_tex(0x0Fu, raw, NULL);
        decode_dxt_32x32(raw, 1, out->rgba);
        out->valid = 1;
        return 1;
    } else if (rt == 0x61u) {
        out->color = 0x0Eu;
        out->hash = hash_tex(0x0Eu, raw, NULL);
        decode_dxt_32x32(raw, 0, out->rgba);
        out->valid = 1;
        return 1;
    } else if (rt == 0x7Bu) {
        uint32_t next_off = (uint32_t)xsh[sh_off + 1] |
                            ((uint32_t)xsh[sh_off + 2] << 8) |
                            ((uint32_t)xsh[sh_off + 3] << 16);
        size_t pal_off = (size_t)sh_off + (size_t)next_off;
        if (next_off == 0 || pal_off + 16u + 1024u > xsh_sz)
            return 0;
        const uint8_t *pal = xsh + pal_off + 16u;
        out->color = 0x0Bu;
        out->hash = hash_tex(0x0Bu, raw, pal);
        decode_pal8_swizzled_32x32(raw, pal, out->rgba);
        out->valid = 1;
        return 1;
    }
    return 0;
}

static int extract_shpx_shape_by_name(const uint8_t *xsh, size_t xsh_sz,
                                      const char *name, DecodedShape *out)
{
    if (xsh_sz < 16) return 0;
    if (memcmp(xsh, "SHPX", 4) != 0 && memcmp(xsh, "ShpX", 4) != 0)
        return 0;
    uint32_t num = rd_le32(xsh + 8);
    for (uint32_t i = 0; i < num && 16u + (i + 1u) * 8u <= xsh_sz; i++) {
        char nm[5];
        memcpy(nm, xsh + 16u + i * 8u, 4);
        nm[4] = '\0';
        for (int k = 3; k >= 0 && (nm[k] == ' ' || nm[k] == '\0'); k--)
            nm[k] = '\0';
        if (strcmp(nm, name) == 0)
            return extract_shpx_shape_by_index(xsh, xsh_sz, i, out);
    }
    return 0;
}

static void register_swap_pair(const DecodedShape *a, const DecodedShape *b, BtnKind kind)
{
    if (!a->valid || !b->valid) return;
    add_entry(a->hash, a->color, kind, b->rgba);
    add_entry(b->hash, b->color, kind, a->rgba);
}

/* ── Loaders for screens.viv & misc.viv ──────────────────────────────── */
static void load_screens_viv(const char *path)
{
    FILE *fp = fopen(path, "rb");
    if (!fp) {
        fprintf(stderr, "[buttons] cannot open %s\n", path);
        return;
    }

    /* 1. Front-end / Menus: screens/feloader.big (A/B/X/Y normal + highlight) */
    size_t sz = 0;
    uint8_t *big = big_file_read_entry(fp, "screens/feloader.big", &sz);
    if (big) {
        size_t xsz = 0;
        const uint8_t *xsh = big_mem_find_xsh(big, sz, &xsz);
        if (xsh) {
            DecodedShape a0, a1, b0, b1, x0, x1, y0, y1;
            extract_shpx_shape_by_name(xsh, xsz, "113", &a0);
            extract_shpx_shape_by_name(xsh, xsz, "115", &a1);
            extract_shpx_shape_by_name(xsh, xsz, "118", &b0);
            extract_shpx_shape_by_name(xsh, xsz, "120", &b1);
            extract_shpx_shape_by_name(xsh, xsz, "123", &y0);
            extract_shpx_shape_by_name(xsh, xsz, "125", &y1);
            extract_shpx_shape_by_name(xsh, xsz, "128", &x0);
            extract_shpx_shape_by_name(xsh, xsz, "130", &x1);
            register_swap_pair(&a0, &b0, BTN_KIND_SWAP_AB);
            register_swap_pair(&a1, &b1, BTN_KIND_SWAP_AB);
            register_swap_pair(&x0, &y0, BTN_KIND_SWAP_XY);
            register_swap_pair(&x1, &y1, BTN_KIND_SWAP_XY);
        }
        free(big);
    }

    /* 2. Gym/Story white-ring face buttons: screens/story/gym.big */
    big = big_file_read_entry(fp, "screens/story/gym.big", &sz);
    if (big) {
        size_t xsz = 0;
        const uint8_t *xsh = big_mem_find_xsh(big, sz, &xsz);
        if (xsh) {
            DecodedShape a0, a1, b0, b1, x0, x1, y0, y1;
            extract_shpx_shape_by_name(xsh, xsz, "215", &a0);
            extract_shpx_shape_by_name(xsh, xsz, "217", &a1);
            extract_shpx_shape_by_name(xsh, xsz, "220", &b0);
            extract_shpx_shape_by_name(xsh, xsz, "222", &b1);
            extract_shpx_shape_by_name(xsh, xsz, "225", &y0);
            extract_shpx_shape_by_name(xsh, xsz, "227", &y1);
            extract_shpx_shape_by_name(xsh, xsz, "230", &x0);
            extract_shpx_shape_by_name(xsh, xsz, "232", &x1);
            register_swap_pair(&a0, &b0, BTN_KIND_SWAP_AB);
            register_swap_pair(&a1, &b1, BTN_KIND_SWAP_AB);
            register_swap_pair(&x0, &y0, BTN_KIND_SWAP_XY);
            register_swap_pair(&x1, &y1, BTN_KIND_SWAP_XY);
        }
        free(big);
    }

    /* 3. Menu L / R shoulder icons: screens/story/trophies.big -> Switch L / R */
    big = big_file_read_entry(fp, "screens/story/trophies.big", &sz);
    if (big) {
        size_t xsz = 0;
        const uint8_t *xsh = big_mem_find_xsh(big, sz, &xsz);
        if (xsh) {
            DecodedShape l0, l1, r0, r1;
            uint8_t sw_l0[32 * 32 * 4], sw_l1[32 * 32 * 4];
            uint8_t sw_r0[32 * 32 * 4], sw_r1[32 * 32 * 4];
            make_switch_shoulder_icon(sw_l0, 0, 1, 0);
            make_switch_shoulder_icon(sw_l1, 0, 1, 1);
            make_switch_shoulder_icon(sw_r0, 1, 1, 0);
            make_switch_shoulder_icon(sw_r1, 1, 1, 1);
            if (extract_shpx_shape_by_name(xsh, xsz, "16", &l0))
                add_entry(l0.hash, l0.color, BTN_KIND_ALWAYS, sw_l0);
            if (extract_shpx_shape_by_name(xsh, xsz, "18", &l1))
                add_entry(l1.hash, l1.color, BTN_KIND_ALWAYS, sw_l1);
            if (extract_shpx_shape_by_name(xsh, xsz, "21", &r0))
                add_entry(r0.hash, r0.color, BTN_KIND_ALWAYS, sw_r0);
            if (extract_shpx_shape_by_name(xsh, xsz, "23", &r1))
                add_entry(r1.hash, r1.color, BTN_KIND_ALWAYS, sw_r1);
        }
        free(big);
    }

    fclose(fp);
}

static void load_misc_viv(const char *path)
{
    FILE *fp = fopen(path, "rb");
    if (!fp) {
        fprintf(stderr, "[buttons] cannot open %s\n", path);
        return;
    }

    size_t xsz = 0;
    /* 1. In-game Pause menu A/B/X/Y (DXT3) */
    uint8_t *xsh = big_file_read_entry(fp, "pause.xsh", &xsz);
    if (xsh) {
        DecodedShape a, b, x, y;
        extract_shpx_shape_by_index(xsh, xsz, 14, &a);
        extract_shpx_shape_by_index(xsh, xsz, 15, &b);
        extract_shpx_shape_by_index(xsh, xsz, 16, &x);
        extract_shpx_shape_by_index(xsh, xsz, 17, &y);
        register_swap_pair(&a, &b, BTN_KIND_SWAP_AB);
        register_swap_pair(&x, &y, BTN_KIND_SWAP_XY);
        free(xsh);
    }

    /* 2. In-game Tutorial HUD: L/R (Switch icons) + A/B/X/Y (PAL8)
     * Load both English (hudTutor.xsh) and French/PT-BR (hudTutrF.xsh). */
    static const char *const kTutorNames[2] = { "hudTutor.xsh", "hudTutrF.xsh" };
    for (int ti = 0; ti < 2; ti++) {
        xsh = big_file_read_entry(fp, kTutorNames[ti], &xsz);
        if (xsh) {
            DecodedShape l_btn, r_btn, a, b, x, y;
            uint8_t sw_l[32 * 32 * 4], sw_r[32 * 32 * 4];
            make_switch_shoulder_icon(sw_l, 0, 0, 0);
            make_switch_shoulder_icon(sw_r, 1, 0, 0);
            if (extract_shpx_shape_by_index(xsh, xsz, 0, &l_btn))
                add_entry(l_btn.hash, l_btn.color, BTN_KIND_ALWAYS, sw_l);
            if (extract_shpx_shape_by_index(xsh, xsz, 1, &r_btn))
                add_entry(r_btn.hash, r_btn.color, BTN_KIND_ALWAYS, sw_r);
            extract_shpx_shape_by_index(xsh, xsz, 2, &a);
            extract_shpx_shape_by_index(xsh, xsz, 3, &b);
            extract_shpx_shape_by_index(xsh, xsz, 4, &x);
            extract_shpx_shape_by_index(xsh, xsz, 5, &y);
            register_swap_pair(&a, &b, BTN_KIND_SWAP_AB);
            register_swap_pair(&x, &y, BTN_KIND_SWAP_XY);
            free(xsh);
        }
    }

    /* 3. In-game Popups A/B/X/Y (PAL8): English (popups.xsh) + French/PT-BR (popupsF.xsh) */
    static const char *const kPopupNames[2] = { "popups.xsh", "popupsF.xsh" };
    for (int pi = 0; pi < 2; pi++) {
        xsh = big_file_read_entry(fp, kPopupNames[pi], &xsz);
        if (xsh) {
            DecodedShape a, b, x, y;
            extract_shpx_shape_by_index(xsh, xsz, 7, &a);
            extract_shpx_shape_by_index(xsh, xsz, 4, &b);
            extract_shpx_shape_by_index(xsh, xsz, 5, &x);
            extract_shpx_shape_by_index(xsh, xsz, 6, &y);
            register_swap_pair(&a, &b, BTN_KIND_SWAP_AB);
            register_swap_pair(&x, &y, BTN_KIND_SWAP_XY);
            free(xsh);
        }
    }

    fclose(fp);
}

/* ── Public API ──────────────────────────────────────────────────────── */
void defjam_button_icons_init(const char *game_root)
{
    if (s_initialized || !game_root || !*game_root)
        return;
    s_initialized = 1;
    s_entry_count = 0;

    char path[512];
    const char *lang_dir = getenv("DEFJAM_LANG_DIR");
    snprintf(path, sizeof(path), "%s/screens/screens.viv", game_root);
    load_screens_viv(path);

    snprintf(path, sizeof(path), "%s/assets/misc.viv",
             (lang_dir && lang_dir[0]) ? lang_dir : game_root);
    load_misc_viv(path);

    fprintf(stderr, "[buttons] loaded %d visual button icon overrides (swap A/B, X/Y + Switch L/R)\n",
            s_entry_count);
}

uint32_t defjam_button_icons_generation(void)
{
    return (uint32_t)((xbox_nx_get_swap_ab() ? 1u : 0u) |
                      (xbox_nx_get_swap_xy() ? 2u : 0u));
}

const uint8_t *defjam_button_icons_lookup(uint32_t color,
                                          const uint8_t *raw_data,
                                          const uint8_t *pal_bgra)
{
    if (!s_initialized || s_entry_count == 0 || !raw_data)
        return NULL;
    if (color != 0x0Fu && color != 0x0Eu && color != 0x0Bu)
        return NULL;
    if (color == 0x0Bu && !pal_bgra)
        return NULL;

    uint64_t h = hash_tex(color, raw_data, pal_bgra);
    for (int i = 0; i < s_entry_count; i++) {
        const BtnEntry *e = &s_entries[i];
        if (e->hash == h && e->color == color) {
            if (e->kind == BTN_KIND_ALWAYS)
                return e->rgba;
            if (e->kind == BTN_KIND_SWAP_AB && xbox_nx_get_swap_ab())
                return e->rgba;
            if (e->kind == BTN_KIND_SWAP_XY && xbox_nx_get_swap_xy())
                return e->rgba;
            return NULL;
        }
    }
    return NULL;
}
