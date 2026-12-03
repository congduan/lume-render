#ifndef LUME_RENDER_FONT_H
#define LUME_RENDER_FONT_H
#include <stddef.h>
#include <stdint.h>

typedef struct {
    uint32_t codepoint, bitmap_index;
    uint16_t adv_w; /* LVGL 8.4 fixed point */
    uint8_t box_w, box_h;
    int8_t ofs_x, ofs_y;
    uint16_t source_gid;
} lume_glyph_t;

typedef struct {
    const lume_glyph_t *glyphs;
    size_t count;
    const uint8_t *bitmap;
    uint8_t bpp, line_height, base_line;
    const uint8_t *kern_left, *kern_right;
    const int8_t *kern_values;
    uint8_t kern_right_count, kern_scale;
} lume_font_t;

extern const lume_font_t lume_font_14, lume_font_20, lume_font_32, lume_font_16_cjk;
const lume_font_t *lume_font_for_size(int px);
const lume_glyph_t *lume_font_lookup(const lume_font_t *font, uint32_t cp,
                                     const lume_font_t **resolved);
int lume_font_advance(const lume_font_t *font, const lume_glyph_t *glyph,
                      const lume_glyph_t *next);
uint32_t lume_utf8_next(const char **text);
uint8_t lume_glyph_coverage(const lume_font_t *font, const lume_glyph_t *glyph,
                            uint32_t pixel);
/* Text blitter's bounded, allocation-free decoded glyph cache. Disabling is
 * useful for a byte-exact host oracle and baseline benchmark. */
void lume_glyph_cache_enable(int enabled);
void lume_glyph_cache_reset(void);
void lume_glyph_cache_stats(uint32_t *hits, uint32_t *misses);
#endif
