#include "lume_render_font.h"

const lume_font_t *lume_font_for_size(int px)
{
    const lume_font_t *font = &lume_font_14;
    int best = 14;
    if (px > 0) {
        if ((px > 20 ? px - 20 : 20 - px) < (px > best ? px - best : best - px)) {
            font = &lume_font_20; best = 20;
        }
        if ((px > 32 ? px - 32 : 32 - px) < (px > best ? px - best : best - px)) {
            font = &lume_font_32;
        }
    }
    return font;
}

static const lume_glyph_t *find(const lume_font_t *font, uint32_t cp)
{
    size_t lo = 0, hi = font->count;
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        if (font->glyphs[mid].codepoint < cp) lo = mid + 1;
        else hi = mid;
    }
    return lo < font->count && font->glyphs[lo].codepoint == cp ? &font->glyphs[lo] : 0;
}

const lume_glyph_t *lume_font_lookup(const lume_font_t *font, uint32_t cp,
                                     const lume_font_t **resolved)
{
    if (!font) font = &lume_font_14;
    const lume_glyph_t *g = find(font, cp);
    if (g) { if (resolved) *resolved = font; return g; }
    g = find(&lume_font_16_cjk, cp);
    if (g) { if (resolved) *resolved = &lume_font_16_cjk; return g; }
    g = find(font, '?');
    if (resolved) *resolved = font;
    return g;
}

int lume_font_advance(const lume_font_t *font, const lume_glyph_t *glyph,
                      const lume_glyph_t *next)
{
    if (!font || !glyph) return 0;
    int adv = glyph->adv_w;
    if (next && font->kern_values) {
        uint8_t left = font->kern_left[glyph->source_gid];
        uint8_t right = font->kern_right[next->source_gid];
        if (left && right) {
            int k = font->kern_values[(left - 1) * font->kern_right_count + right - 1];
            adv += (k * font->kern_scale) >> 4;
        }
    }
    return (adv + 8) >> 4;
}

uint32_t lume_utf8_next(const char **text)
{
    const unsigned char *s = (const unsigned char *)*text;
    if (!*s) return 0;
    uint32_t cp = *s++;
    if (cp < 0x80) { *text = (const char *)s; return cp; }
    int count; uint32_t minimum;
    if (cp >= 0xc2 && cp <= 0xdf) { cp &= 0x1f; count = 1; minimum = 0x80; }
    else if (cp >= 0xe0 && cp <= 0xef) { cp &= 0x0f; count = 2; minimum = 0x800; }
    else if (cp >= 0xf0 && cp <= 0xf4) { cp &= 0x07; count = 3; minimum = 0x10000; }
    else { *text = (const char *)s; return 0xfffd; }
    const unsigned char *end = s + count;
    for (; s < end; s++) if (!*s || (*s & 0xc0) != 0x80) {
        *text = (const char *)s; return 0xfffd;
    }
    s = (const unsigned char *)*text + 1;
    for (int i = 0; i < count; i++) cp = (cp << 6) | (s[i] & 0x3f);
    *text = (const char *)end;
    if (cp < minimum || cp > 0x10ffff || (cp >= 0xd800 && cp <= 0xdfff)) return 0xfffd;
    return cp;
}

uint8_t lume_glyph_coverage(const lume_font_t *font, const lume_glyph_t *glyph,
                            uint32_t pixel)
{
    if (!font || !glyph || pixel >= (uint32_t)glyph->box_w * glyph->box_h) return 0;
    uint32_t bit = pixel * font->bpp;
    uint8_t value = font->bitmap[glyph->bitmap_index + bit / 8];
    uint8_t mask = (1u << font->bpp) - 1u;
    value = (value >> (8 - font->bpp - bit % 8)) & mask;
    return font->bpp == 2 ? value * 85 : value * 17;
}
