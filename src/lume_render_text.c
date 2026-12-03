#include "lume_render.h"
#include "lume_raster.h"

static int32_t advance(const lume_font_t *font, uint32_t cp, uint32_t next_cp)
{
    const lume_font_t *resolved, *next_font;
    const lume_glyph_t *g = lume_font_lookup(font, cp, &resolved);
    const lume_glyph_t *next = next_cp ? lume_font_lookup(font, next_cp, &next_font) : 0;
    if (next && next_font != resolved) next = 0;
    return lume_font_advance(resolved, g, next);
}

static uint32_t peek(const char *s)
{
    return lume_utf8_next(&s);
}

static int32_t dots_width(const lume_font_t *font)
{
    return advance(font, '.', '.') * 2 + advance(font, '.', 0);
}

static int32_t word_width(const lume_font_t *font, const char *s)
{
    int32_t width = 0;
    while (*s) {
        uint32_t cp = lume_utf8_next(&s);
        if (cp == ' ' || cp == '\n' || cp == '\r' || cp == '\t') break;
        width += advance(font, cp, peek(s));
    }
    return width;
}

static int32_t line_width(const lume_font_t *font, const char *s,
                          int32_t max_width, lume_text_mode_t mode)
{
    int32_t width = 0;
    int32_t dot_w = mode == LUME_TEXT_DOTS ? dots_width(font) : 0;
    while (*s) {
        uint32_t cp = lume_utf8_next(&s), next = peek(s);
        if (cp == '\n') break;
        if (cp == '\r') continue;
        int32_t adv = advance(font, cp, next);
        if (max_width > 0) {
            if (mode == LUME_TEXT_WRAP && cp == ' ' && width > 0 &&
                width + adv + word_width(font, s) > max_width) break;
            if (mode == LUME_TEXT_WRAP && width > 0 && width + adv > max_width) break;
            if (mode == LUME_TEXT_DOTS && (width + adv > max_width ||
                (next && width + adv + dot_w > max_width))) return max_width;
        }
        width += adv;
    }
    return max_width > 0 && width > max_width ? max_width : width;
}

static int32_t aligned_x(const lume_font_t *font, const char *s,
                         int32_t max_width, lume_text_mode_t mode,
                         lume_text_align_t align)
{
    if (max_width <= 0 || align == LUME_TEXT_LEFT) return 0;
    int32_t spare = max_width - line_width(font, s, max_width, mode);
    return align == LUME_TEXT_RIGHT ? spare : spare / 2;
}

static void glyph_blit(lume_raster_surf_t *surf, const lume_font_t *primary,
                       uint32_t cp, int32_t x, int32_t y,
                       int32_t clip_x0, int32_t clip_y0,
                       int32_t clip_x1, int32_t clip_y1)
{
    if (clip_x0 < 0) clip_x0 = 0;
    if (clip_y0 < 0) clip_y0 = 0;
    if (clip_x1 > surf->w) clip_x1 = surf->w;
    if (clip_y1 > surf->h) clip_y1 = surf->h;
    if (clip_x0 >= clip_x1 || clip_y0 >= clip_y1) return;
    const lume_font_t *resolved;
    const lume_glyph_t *g = lume_font_lookup(primary, cp, &resolved);
    if (!g) return;
    int32_t gx = x + g->ofs_x;
    int32_t gy = y + primary->line_height - primary->base_line - g->box_h - g->ofs_y;
    int32_t r0 = clip_y0 > gy ? clip_y0 - gy : 0;
    int32_t r1 = clip_y1 - gy < (int32_t)g->box_h ? clip_y1 - gy : (int32_t)g->box_h;
    int32_t c0 = clip_x0 > gx ? clip_x0 - gx : 0;
    int32_t c1 = clip_x1 - gx < (int32_t)g->box_w ? clip_x1 - gx : (int32_t)g->box_w;
    if (r0 >= r1 || c0 >= c1) return;
    for (int32_t row = r0; row < r1; row++) {
        int32_t py = gy + row;
        for (int32_t col = c0; col < c1; col++) {
            uint8_t alpha = lume_glyph_coverage(resolved, g, (uint32_t)row * g->box_w + (uint32_t)col);
            if (alpha) lume_raster_put(surf, gx + col, py, alpha == 255 ? 256 : (alpha * 256 + 127) / 255);
        }
    }
}

static void layout(const lume_font_t *font, const char *utf8,
                   int32_t max_width, int32_t max_height, lume_text_mode_t mode,
                   lume_text_align_t align,
                   lume_raster_surf_t *surf, int32_t x, int32_t y,
                   int32_t *out_width, int32_t *out_height)
{
    if (!font) font = &lume_font_14;
    if (!utf8) utf8 = "";
    int32_t pen = 0, max_pen = 0, line = 0;
    int32_t clip_x1 = max_width > 0 ? x + max_width : (surf ? surf->w : INT32_MAX);
    int32_t clip_y1 = max_height > 0 ? y + max_height : (surf ? surf->h : INT32_MAX);
    int32_t dot_w = mode == LUME_TEXT_DOTS ? dots_width(font) : 0;
    int32_t xoff = aligned_x(font, utf8, max_width, mode, align);
    for (const char *s = utf8; *s;) {
        const char *cp_start = s;
        uint32_t cp = lume_utf8_next(&s);
        uint32_t next_cp = peek(s);
        if (cp == '\r') continue;
        if (cp == '\n') {
            if (mode == LUME_TEXT_DOTS) break;
            if (pen > max_pen) max_pen = pen;
            pen = 0; line++;
            if (max_height > 0 && (line + 1) * font->line_height > max_height) break;
            xoff = aligned_x(font, s, max_width, mode, align);
            continue;
        }
        int32_t adv = advance(font, cp, next_cp);
        if (mode == LUME_TEXT_WRAP && max_width > 0 && cp == ' ' && pen > 0 &&
            pen + adv + word_width(font, s) > max_width) {
            if (pen > max_pen) max_pen = pen;
            pen = 0; line++;
            if (max_height > 0 && (line + 1) * font->line_height > max_height) break;
            xoff = aligned_x(font, s, max_width, mode, align);
            continue;
        }
        if (max_width > 0 && (pen + adv > max_width ||
            (mode == LUME_TEXT_DOTS && next_cp && pen + adv + dot_w > max_width))) {
            if (mode == LUME_TEXT_WRAP && pen > 0) {
                if (pen > max_pen) max_pen = pen;
                pen = 0; line++;
                if (max_height > 0 && (line + 1) * font->line_height > max_height) break;
                xoff = aligned_x(font, cp_start, max_width, mode, align);
            }
            if (mode == LUME_TEXT_WRAP && adv > max_width) {
                if (surf) glyph_blit(surf, font, cp, x + xoff, y + line * font->line_height,
                                     x, y, clip_x1, clip_y1);
                pen = max_width;
                continue;
            }
            if (mode == LUME_TEXT_DOTS) {
                if (max_width > 0) {
                    /* Draw the ellipsis inside the same bounded line. */
                    int32_t dot_x = pen;
                    if (dot_x + dot_w > max_width) dot_x = max_width - dot_w;
                    if (dot_x < 0) dot_x = 0;
                    if (surf) for (int k = 0; k < 3; k++) {
                        glyph_blit(surf, font, '.', x + xoff + dot_x, y + line * font->line_height,
                                   x, y, clip_x1, clip_y1);
                        dot_x += advance(font, '.', k < 2 ? '.' : 0);
                    }
                    pen = max_width;
                }
                break;
            } else if (mode == LUME_TEXT_CLIP) {
                if (surf) glyph_blit(surf, font, cp, x + xoff + pen, y + line * font->line_height,
                                     x, y, clip_x1, clip_y1);
                pen = max_width;
                break;
            }
        }
        if (surf) glyph_blit(surf, font, cp, x + xoff + pen, y + line * font->line_height,
                             x, y, clip_x1, clip_y1);
        pen += adv;
    }
    if (pen > max_pen) max_pen = pen;
    if (out_width) *out_width = max_pen;
    if (out_height) *out_height = (line + 1) * font->line_height;
}

void lume_render_measure(const lume_font_t *font, const char *utf8,
                         int32_t max_width, lume_text_mode_t mode,
                         int32_t *width, int32_t *height)
{
    layout(font, utf8, max_width, 0, mode, LUME_TEXT_LEFT, 0, 0, 0, width, height);
}

void lume_render_draw_text(uint16_t *pixels, int32_t width, int32_t height,
                           uint32_t stride, const lume_draw_cmd_t *cmd)
{
    (void)lume_raster_line;
    (void)lume_raster_arc;
    (void)lume_raster_blit;
    lume_raster_surf_t s = {.px=pixels, .w=width, .h=height, .stride=stride};
    s.opacity = cmd->opacity;
    lume_raster_set_color(&s, cmd->color);
    layout(cmd->font, cmd->utf8, cmd->w, cmd->h, cmd->text_mode, cmd->text_align,
           &s, cmd->x, cmd->y, 0, 0);
}
