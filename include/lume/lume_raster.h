/*
 * lume_raster.h — anti-aliased stroke rasteriser for canvas draw ops (r47),
 * extended with the native anti-aliased annulus arc in r48 (backlog item 2).
 *
 * Rendering backlog item 1 (docs/roadmap.md): canvas_line() stamped an
 * axis-aligned square brush along an integer Bresenham centreline and
 * canvas_disc() wrote pure colour, so every stroke edge was a hard 1 px
 * staircase — a 4-5 px stroke turned into 4-5 px steps, which is what made
 * gauge arcs look blocky. Sampling density was never the problem (at r=158 a
 * 2 deg step is a 5.5 px chord with a 0.024 px sagitta), so the fix is
 * per-pixel coverage, not finer polylines.
 *
 * Coverage model (all integer, no float, no per-pixel sqrt):
 *   distance d from the pixel to the stroke centreline (exact point-to-
 *   segment distance, endpoint-clamped — the cap is the round end of the
 *   segment), coverage full for d <= hw, zero for d >= hw+1, linear in
 *   between (1 px feather). hw = (width-1)/2 keeps the previous envelope:
 *   the painted band is width-1 hard pixels plus a 1 px feather on each
 *   side, i.e. total width+1.
 * Rings replace the old eight-stamp circle (which double-covered the four
 * diagonal stamp sites, leaving visible seam bumps): coverage from the band
 * distance |d - R| against the same hw/feather rule, so a ring is one
 * continuous annulus with a smooth inner and outer edge.
 *
 * Blending is RGB565 (the canvas buffer format): channels are extracted,
 * mixed at alpha/256 precision with a rounding shift, and repacked. A fully
 * covered pixel short-circuits to an opaque store, so opaque interiors are
 * bit-identical to the old rasteriser — the needle-erase contract in
 * examples/speedometer (opaque fillRect under a repaint) is untouched.
 *
 * Feeding the algorithm with both segment endpoints again on shared joints
 * (polylines arrive as separate two-point ops) can double-blend the joint
 * pixel when both sides are partial: blend(blend(bg,a1),a2) instead of a
 * clamped union. Opaque cores are unaffected; partial-over-partial differs
 * by at most one feather pixel at joints — far less visible than the dark
 * seam it replaces. Recorded in docs/KNOWN-SIMPLIFICATIONS.md (r47).
 *
 * Header-only and freestanding on purpose: tests/canvas_aa.c compiles it
 * directly on the host (gcc -I firmware/components/lume-ui-bridge/include)
 * and exercises coverage, blending, seams and stride handling without the
 * bridge or LVGL. Only <stdint.h> is required.
 */
#ifndef LUME_RASTER_H
#define LUME_RASTER_H

#include <stdint.h>
#include <stddef.h>   /* size_t: freestanding host compiles need it explicit */

/* Max stroke width accepted by the prelude is 16 (canvasInt clamp), so the
 * feathered envelope per row/column is hw+1 <= 9 pixels on either side of
 * the centreline. Kept as a named bound for the host assertions. */
#define LUME_RASTER_MAX_HW 8

typedef struct {
    uint16_t *px;      /* RGB565 pixels, row-major                         */
    int32_t w, h;      /* visible size in pixels                           */
    uint32_t stride;   /* pixels per row (>= w; padding must stay intact)  */
    uint16_t color;    /* stroke colour, RGB565                            */
    uint16_t sr5, sg6, sb5; /* colour channels premultiplied by 256        */
    uint16_t opacity; /* 0 = legacy opaque, else Q8 alpha + 1 */
} lume_raster_surf_t;

/* floor(sqrt(v)) for 0 <= v < 2^62, classic restoring square root in 64
 * bits. Callers pass d2 << 16 to get the distance in 8.8 fixed point
 * (isqrt(d2*65536) == 256*d), which preserves sub-pixel resolution for the
 * 1 px feather — a plain integer isqrt(d2) quantises every feather pixel to
 * the same value and erases the feather entirely. */
static inline int32_t lume_raster_isqrt(int64_t v)
{
    int64_t root = 0, bit = (int64_t)1 << 62;
    while (bit > v) bit >>= 2;
    while (bit) {
        if (v >= root + bit) { v -= root + bit; root = (root >> 1) + bit; }
        else root >>= 1;
        bit >>= 2;
    }
    return (int32_t)root;
}

static inline void lume_raster_set_color(lume_raster_surf_t *s, uint16_t c)
{
    s->color = c;
    s->sr5 = (uint16_t)((c >> 11) & 31u);
    s->sg6 = (uint16_t)((c >> 5) & 63u);
    s->sb5 = (uint16_t)(c & 31u);
}

static inline uint16_t lume_raster_blend(const lume_raster_surf_t *s,
                                         uint16_t dst, int32_t a);

/* Opaque clipped primitives shared by the optional draw-list renderer.
 * 32-bit word-pair span fill keeps full-screen PSRAM fills ~2x faster and
 * replaces the per-pixel corner test in rounded rects with one isqrt per
 * corner row (bit-identical coverage). */
static inline void lume_raster_fill_span(uint16_t *row, int32_t x0, int32_t x1,
                                         uint16_t c)
{
    int32_t n = x1 - x0;
    if (n <= 0) return;
    uint16_t *dst = row + x0;
    if (((uintptr_t)dst) & 2u) { *dst++ = c; n--; }
    uint32_t pair = ((uint32_t)c << 16) | c;
    uint32_t *dst32 = (uint32_t *)dst;
    while (n >= 2) { *dst32++ = pair; n -= 2; }
    if (n) *(uint16_t *)dst32 = c;
}

static inline void lume_raster_fill_rect(const lume_raster_surf_t *s,
                                         int32_t x, int32_t y, int32_t w, int32_t h)
{
    if (w <= 0 || h <= 0) return;
    int64_t right = (int64_t)x + w, bottom = (int64_t)y + h;
    int32_t x0 = x < 0 ? 0 : x, y0 = y < 0 ? 0 : y;
    int32_t x1 = right > s->w ? s->w : (int32_t)right;
    int32_t y1 = bottom > s->h ? s->h : (int32_t)bottom;
    if (x0 >= x1) return;
    for (int32_t yy = y0; yy < y1; yy++) {
        uint16_t *row = s->px + (size_t)yy * s->stride;
        if (!s->opacity) lume_raster_fill_span(row, x0, x1, s->color);
        else for (int32_t xx = x0; xx < x1; xx++)
            row[xx] = lume_raster_blend(s, row[xx], s->opacity - 1u);
    }
}

/* r307: coverage 0..256 of one pixel against a rounded rect, sampled at the
 * pixel centre (px+0.5, py+0.5) in 8.8 fixed point. Straight edges stay hard;
 * the corner boundary gets a 1 px alpha transition, matching the class of LVGL
 * circ_calc_aa4 mask semantics without an AA lookup table. Sampling at pixel
 * centres (not corners) is required to line the outermost corner row up with
 * lv_draw_sw's radius mask (the 218 px launcher_grid bezel was 1 px low). */
static inline int32_t lume_raster_round_cov_at(int32_t x, int32_t y, int32_t w,
                                               int32_t h, int32_t radius,
                                               int32_t px, int32_t py)
{
    if (px < x || px >= x + w || py < y || py >= y + h) return 0;
    if (radius <= 0) return 256;
    int32_t px8 = (px << 8) + 128, py8 = (py << 8) + 128;
    int32_t cxL = x + radius, cxR = x + w - radius;
    int32_t cyT = y + radius, cyB = y + h - radius;
    int left = px < cxL, right = px >= cxR;
    int top = py < cyT, bottom = py >= cyB;
    int32_t cov = 256;
    if ((top || bottom) && (left || right)) {
        int32_t cx = left ? cxL : cxR;
        int32_t cy = top ? cyT : cyB;
        int64_t dy8 = (int64_t)py8 - ((int64_t)cy << 8);
        if (dy8 < 0) dy8 = -dy8;
        int64_t rr = (int64_t)radius * radius;
        int64_t v = (rr << 16) - dy8 * dy8;
        if (v <= 0) return 0;
        int32_t dx8 = lume_raster_isqrt(v);
        int64_t b8 = left ? ((int64_t)cx << 8) - dx8 : ((int64_t)cx << 8) + dx8;
        int64_t d8 = left ? (int64_t)px8 - b8 : b8 - (int64_t)px8;
        int64_t cc = d8 + 128;
        if (cc < 0) cc = 0;
        if (cc > 256) cc = 256;
        cov = (int32_t)cc;
    }
    int32_t lc = px8 - (x << 8) + 128;
    int32_t rc = ((x + w) << 8) - px8 + 128;
    if (lc < cov) cov = lc;
    if (rc < cov) cov = rc;
    return cov < 0 ? 0 : (cov > 256 ? 256 : cov);
}

static inline void lume_raster_fill_rounded_rect(const lume_raster_surf_t *s,
                                                 int32_t x, int32_t y, int32_t w,
                                                 int32_t h, int32_t radius)
{
    if (w <= 0 || h <= 0) return;
    if (radius < 0) radius = 0;
    if (radius > w / 2) radius = w / 2;
    if (radius > h / 2) radius = h / 2;
    if (!radius) { lume_raster_fill_rect(s, x, y, w, h); return; }
    int64_t right = (int64_t)x + w, bottom = (int64_t)y + h;
    int32_t x0 = x < 0 ? 0 : x, y0 = y < 0 ? 0 : y;
    int32_t x1 = right > s->w ? s->w : (int32_t)right;
    int32_t y1 = bottom > s->h ? s->h : (int32_t)bottom;
    if (x0 >= x1) return;
    for (int32_t yy = y0; yy < y1; yy++) {
        uint16_t *row = s->px + (size_t)yy * s->stride;
        /* Straight middle rows keep the word-pair fast path byte-identical. */
        if (yy >= y + radius && (int64_t)yy < bottom - radius) {
            if (!s->opacity) lume_raster_fill_span(row, x0, x1, s->color);
            else for (int32_t xx = x0; xx < x1; xx++)
                row[xx] = lume_raster_blend(s, row[xx], s->opacity - 1u);
            continue;
        }
        for (int32_t xx = x0; xx < x1; xx++) {
            int32_t cov = lume_raster_round_cov_at(x, y, w, (int32_t)h, radius, xx, yy);
            if (!cov) continue;
            int32_t a = s->opacity ? (cov * (int32_t)(s->opacity - 1u) + 128) >> 8 : cov;
            row[xx] = a >= 256 ? s->color : lume_raster_blend(s, row[xx], a);
        }
    }
}

#if defined(LUME_R311_LVGL_EXACT_MIX)
static inline uint16_t lume_raster_mix565_lvgl(uint16_t fg, uint16_t bg, int32_t a);
#endif

/* r307: LVGL-style border ring. Rect border is a hard 4-strip ring;
 * rounded border is outer_minus_inner coverage with a 1 px corner feather. */
static inline void lume_raster_draw_border(const lume_raster_surf_t *s,
                                           int32_t x, int32_t y, int32_t w, int32_t h,
                                           int32_t radius, int32_t bw)
{
    if (bw <= 0 || w <= 0 || h <= 0 || bw >= w || bw >= h) return;
    int64_t right = (int64_t)x + w, bottom = (int64_t)y + h;
    int32_t x0 = x < 0 ? 0 : x, y0 = y < 0 ? 0 : y;
    int32_t x1 = right > s->w ? s->w : (int32_t)right;
    int32_t y1 = bottom > s->h ? s->h : (int32_t)bottom;
    if (x0 >= x1 || y0 >= y1) return;
    if (radius > w / 2) radius = w / 2;
    if (radius > h / 2) radius = h / 2;
    if (radius <= 0) {
        lume_raster_fill_rect(s, x, y, w, bw);
        lume_raster_fill_rect(s, x, (int32_t)bottom - bw, w, bw);
        lume_raster_fill_rect(s, x, y + bw, bw, (int32_t)bottom - y - 2 * bw);
        lume_raster_fill_rect(s, (int32_t)right - bw, y + bw, bw,
                              (int32_t)bottom - y - 2 * bw);
        return;
    }
    int32_t irad = radius - bw; if (irad < 0) irad = 0;
    for (int32_t yy = y0; yy < y1; yy++) {
        uint16_t *row = s->px + (size_t)yy * s->stride;
        for (int32_t xx = x0; xx < x1; xx++) {
            int32_t oc = lume_raster_round_cov_at(x, y, w, (int32_t)h, radius, xx, yy);
            if (!oc) continue;
            int32_t ic = lume_raster_round_cov_at(x + bw, y + bw,
                                                   w - 2 * bw, h - 2 * bw, irad, xx, yy);
            int32_t cov = oc - ((ic * oc + 128) >> 8);
            if (cov <= 0) continue;
            int32_t a = s->opacity ? (cov * (int32_t)(s->opacity - 1u) + 128) >> 8 : cov;
#if defined(LUME_R311_LVGL_EXACT_MIX)
            row[xx] = a >= 255 ? s->color : lume_raster_mix565_lvgl(s->color, row[xx], a);
#else
            row[xx] = a >= 256 ? s->color : lume_raster_blend(s, row[xx], a);
#endif
        }
    }
}

/* r307: LVGL light-theme default button shadow (lv_theme_default.c:283-288):
 * 2 px blur, +2 px y offset, grey 0x9E9E9E, 50% opacity. Only the two rows
 * below the button are visible at this offset; the bg fill drawn afterwards
 * covers the rest. s->color is the shadow colour, s->opacity its Q8 alpha. */
static inline void lume_raster_draw_shadow(const lume_raster_surf_t *s,
                                           int32_t x, int32_t y, int32_t w,
                                           int32_t h, int32_t radius)
{
    if (w <= 0 || h <= 0) return;
    if (radius < 0) radius = 0;
    if (radius > w / 2) radius = w / 2;
    if (radius > h / 2) radius = h / 2;
    int32_t y0 = y + h, y1 = y + h + 2;
    int32_t x0 = x < 0 ? 0 : x;
    int32_t x1 = (int64_t)x + w > s->w ? s->w : x + w;
    if (y0 < 0) y0 = 0;
    if (y1 > s->h) y1 = s->h;
    for (int32_t yy = y0; yy < y1; yy++) {
        uint16_t *row = s->px + (size_t)yy * s->stride;
        for (int32_t xx = x0; xx < x1; xx++) {
            int32_t cov = lume_raster_round_cov_at(x, y + 2, w, h, radius, xx, yy);
            if (!cov) continue;
            int32_t a = s->opacity ? (cov * (int32_t)(s->opacity - 1u) + 128) >> 8 : cov;
#if defined(LUME_R311_LVGL_EXACT_MIX)
            row[xx] = a >= 255 ? s->color : lume_raster_mix565_lvgl(s->color, row[xx], a);
#else
            row[xx] = a >= 256 ? s->color : lume_raster_blend(s, row[xx], a);
#endif
        }
    }
}

/* r307/r312: legacy 8-bit RGB565 mix used by the shared Canvas/OFF raster
 * path. This is a straight per-channel `(fg*a + bg*(256-a) + 128) >> 8`
 * blend in packed 5/6/5 space. It is NOT a bit-exact replica of LVGL 9.3.0
 * lv_color_16_16_mix() (firmware/components/lvgl/src/misc/lv_color.c:316-334):
 * that function first quantises the 8-bit alpha to 5 bits with (a+4)>>3 and
 * then mixes in packed 5/6/5, so the two disagree on roughly 67-74% of
 * colour/alpha inputs (r312 host sweep: 30976 combos, 20621 mismatches).
 *
 * The earlier comment here claimed "bit-exact replica ... 0 mismatches",
 * which was wrong and is corrected by r312.
 *
 * ON text glyph AA and the ON-only border/shadow primitives that need to
 * match the LVGL reference instead go through lume_raster_mix565_lvgl()
 * (r311, LUME_R311_LVGL_EXACT_MIX). Canvas primitives (arc/circle/line) and
 * the OFF/LVGL bridge rasterise through this same source, so this legacy
 * path is kept unchanged there for OFF/ON byte parity. a is 0..256; 256
 * maps to full coverage. */
static inline uint16_t lume_raster_mix565(uint16_t fg, uint16_t bg, int32_t a)
{
    if (a <= 0) return bg;
    if (a >= 256) return fg;
    uint32_t dr = (bg >> 11) & 31u, dg = (bg >> 5) & 63u, db = bg & 31u;
    uint32_t sr = (fg >> 11) & 31u, sg = (fg >> 5) & 63u, sb = fg & 31u;
    uint32_t r = (sr * (uint32_t)a + dr * (256u - (uint32_t)a) + 128u) >> 8;
    uint32_t g = (sg * (uint32_t)a + dg * (256u - (uint32_t)a) + 128u) >> 8;
    uint32_t b = (sb * (uint32_t)a + db * (256u - (uint32_t)a) + 128u) >> 8;
    return (uint16_t)((r << 11) | (g << 5) | b);
}

/* r311: ON-only LVGL-exact mask mix. The OFF/LVGL reference draws text and
 * button shadow/border through lv_draw_sw_blend_to_rgb565(), which calls
 * lv_color_16_16_mix() in packed 5/6/5 after (a+4)>>3 quantization. Canvas
 * primitives (arc/circle/line) are shared byte-for-byte with the OFF bridge,
 * so they deliberately keep the legacy lume_raster_mix565() above. */
#if defined(LUME_R311_LVGL_EXACT_MIX)
static inline uint16_t lume_raster_mix565_lvgl(uint16_t fg, uint16_t bg, int32_t a)
{
    if (a <= 0) return bg;
    if (a >= 255) return fg;
    uint32_t mix = ((uint32_t)a + 4u) >> 3;              /* 0..31 */
    uint32_t bgp = (uint32_t)(bg | ((uint32_t)bg << 16)) & 0x7E0F81Fu;
    uint32_t fgp = (uint32_t)(fg | ((uint32_t)fg << 16)) & 0x7E0F81Fu;
    uint32_t res = ((((fgp - bgp) * mix) >> 5) + bgp) & 0x7E0F81Fu;
    return (uint16_t)((res >> 16) | res);
}
#endif

/* dst over-blended with the stroke colour at alpha a (0..256). */
static inline uint16_t lume_raster_blend(const lume_raster_surf_t *s,
                                         uint16_t dst, int32_t a)
{
    return lume_raster_mix565(s->color, dst, a);
}

/* Write one pixel of the stroke at coverage a (0..256). Pixels outside the
 * surface are dropped; the caller's bbox already keeps them rare. */
static inline void lume_raster_put(const lume_raster_surf_t *s,
                                   int32_t px, int32_t py, int32_t a)
{
    if (a <= 0 || px < 0 || py < 0 || px >= s->w || py >= s->h) return;
    if (s->opacity) a = (a * (int32_t)(s->opacity - 1u) + 128) >> 8;
    if (a <= 0) return;
    uint16_t *p = s->px + (size_t)py * s->stride + px;
    *p = (a >= 256) ? s->color : lume_raster_blend(s, *p, a);
}

/* r311: text glyph coverage variant. Mirrors lume_raster_put() but blends
 * through lv_color_16_16_mix() so ON text AA matches the LVGL reference. */
#if defined(LUME_R311_LVGL_EXACT_MIX)
static inline void lume_raster_put_lvgl(const lume_raster_surf_t *s,
                                        int32_t px, int32_t py, int32_t a)
{
    if (a <= 0 || px < 0 || py < 0 || px >= s->w || py >= s->h) return;
    if (s->opacity) a = (a * (int32_t)(s->opacity - 1u) + 128) >> 8;
    if (a <= 0) return;
    uint16_t *p = s->px + (size_t)py * s->stride + px;
    *p = (a >= 255) ? s->color : lume_raster_mix565_lvgl(s->color, *p, a);
}
#endif

/* Anti-aliased stroked segment from (x0,y0) to (x1,y1), width >= 1.
 * Coverage per pixel from the exact point-to-segment distance with a 1 px
 * feather; fully covered pixels store the stroke colour opaquely.
 *
 * Distances are carried in 8.8 fixed point: rounding the closest centreline
 * point to an integer pixel would make every squared distance an integer,
 * and for hw = 0 (width 1-2) the feather band 0 < d < 1 would then contain
 * no pixel centre at all — the stroke would rasterise hard-edged again.
 * Sub-pixel q keeps the feather alive at every width. */
static void lume_raster_line(const lume_raster_surf_t *s,
                             int32_t x0, int32_t y0, int32_t x1, int32_t y1,
                             int32_t width)
{
    if (width < 1) return;
    int32_t hw = (width - 1) >> 1;
    int32_t ext = hw + 1;                       /* feather reaches hw+1 out  */
    int32_t vx = x1 - x0, vy = y1 - y0;
    int32_t len2 = vx * vx + vy * vy;
    int32_t rx0 = (x0 < x1 ? x0 : x1) - ext, rx1 = (x0 < x1 ? x1 : x0) + ext;
    int32_t ry0 = (y0 < y1 ? y0 : y1) - ext, ry1 = (y0 < y1 ? y1 : y0) + ext;
    int64_t opaque2 = (int64_t)(hw << 8) * (hw << 8);   /* d <= hw: full     */
    int64_t zero2 = (int64_t)((hw + 1) << 8) * ((hw + 1) << 8); /* d >= hw+1 */
    int32_t hw8 = hw << 8;
    for (int32_t py = ry0; py <= ry1; py++) {
        if (py < 0 || py >= s->h) continue;
        uint16_t *row = s->px + (size_t)py * s->stride;
        for (int32_t px = rx0; px <= rx1; px++) {
            if (px < 0 || px >= s->w) continue;
            int32_t dx8, dy8;                   /* pixel minus closest point, 8.8 */
            if (len2 == 0) { dx8 = 0; dy8 = 0; }
            else {
                int32_t t = (px - x0) * vx + (py - y0) * vy;
                if (t <= 0) { dx8 = (px - x0) << 8; dy8 = (py - y0) << 8; }
                else if (t >= len2) { dx8 = (px - x1) << 8; dy8 = (py - y1) << 8; }
                else {
                    /* q = p0 + v * t/len2 in 8.8 (64-bit intermediate)     */
                    int32_t qx8 = (x0 << 8) + (int32_t)(((int64_t)vx * t << 8) / len2);
                    int32_t qy8 = (y0 << 8) + (int32_t)(((int64_t)vy * t << 8) / len2);
                    dx8 = (px << 8) - qx8;
                    dy8 = (py << 8) - qy8;
                }
            }
            int64_t d2 = (int64_t)dx8 * dx8 + (int64_t)dy8 * dy8;
            if (d2 >= zero2) continue;
            int32_t a;
            if (d2 <= opaque2) a = 256;
            else a = 256 - ((int32_t)lume_raster_isqrt(d2) - hw8);
            uint16_t *p = row + px;
            *p = (a >= 256) ? s->color : lume_raster_blend(s, *p, a);
        }
    }
}

/* Anti-aliased ring (annulus stroke) of radius r and stroke width.
 * Band distance |d - r| against the same hw/1px-feather rule as lines, so
 * line joints and circle strokes feather identically. A width wider than
 * the diameter degenerates to an anti-aliased disc. Replaces the r46-and-
 * earlier eight-stamp circle, whose diagonal stamps double-covered. */
static void lume_raster_ring(const lume_raster_surf_t *s,
                             int32_t cx, int32_t cy, int32_t r, int32_t width)
{
    if (r < 0 || width < 1) return;
    int32_t hw = (width - 1) >> 1;
    int32_t r_in = r - hw;                      /* inner edge (may be <= 0)  */
    int32_t r_out = r + hw;                     /* outer edge                */
    int32_t ext = r_out + 1;                    /* outer feather reach       */
    /* 8.8 fixed point, same sub-pixel reasoning as lume_raster_line: an
     * integer d2 would quantise the feather to nothing at hw = 0. */
    int64_t out2 = (int64_t)(r_out << 8) * (r_out << 8);
    int64_t outzero2 = (int64_t)((r_out + 1) << 8) * ((r_out + 1) << 8);
    int64_t in2 = r_in > 0 ? (int64_t)(r_in << 8) * (r_in << 8) : 0;
    int64_t hole2 = r_in > 1 ? (int64_t)((r_in - 1) << 8) * ((r_in - 1) << 8) : 0;
    int32_t rout8 = r_out << 8, rinm8 = (r_in - 1) << 8;
    for (int32_t py = cy - ext; py <= cy + ext; py++) {
        if (py < 0 || py >= s->h) continue;
        int32_t dy8 = (py - cy) << 8;
        uint16_t *row = s->px + (size_t)py * s->stride;
        for (int32_t px = cx - ext; px <= cx + ext; px++) {
            if (px < 0 || px >= s->w) continue;
            int32_t dx8 = (px - cx) << 8;
            int64_t d2 = (int64_t)dx8 * dx8 + (int64_t)dy8 * dy8;
            int32_t a;
            if (d2 >= outzero2) continue;
            if (d2 > out2)                       /* outer feather            */
                a = 256 - ((int32_t)lume_raster_isqrt(d2) - rout8);
            else if (r_in > 0 && d2 < hole2) continue;   /* inner hole      */
            else if (r_in > 1 && d2 < in2)       /* inner feather            */
                a = (int32_t)lume_raster_isqrt(d2) - rinm8;
            else a = 256;                        /* full band                */
            uint16_t *p = row + px;
            *p = (a >= 256) ? s->color : lume_raster_blend(s, *p, a);
        }
    }
}

/* r89 axis-aligned ellipse coverage. A pixel is fully inside when its farthest
 * corner is inside, and fully outside when its nearest corner is outside.
 * Only boundary pixels need the 4x4 sub-pixel test. All products fit int64 for
 * the board's <=480px radii; no division, float, lookup table or sqrt. */
static inline int lume_ellipse_inside(int32_t x16, int32_t y16,
                                      int32_t rx16, int32_t ry16)
{
    int64_t xx = (int64_t)x16 * x16, yy = (int64_t)y16 * y16;
    int64_t rxx = (int64_t)rx16 * rx16, ryy = (int64_t)ry16 * ry16;
    return xx * ryy + yy * rxx <= rxx * ryy;
}

static inline int32_t lume_ellipse_coverage(int32_t dx, int32_t dy,
                                             int32_t rx16, int32_t ry16)
{
    if (rx16 < 0 || ry16 < 0) return 0;
    if (rx16 == 0 && ry16 == 0) return (dx == 0 && dy == 0) ? 256 : 0;
    /* A zero axis has zero area; it paints no pixels. */
    if (rx16 == 0 || ry16 == 0) return 0;
    int32_t ax = dx < 0 ? -dx : dx, ay = dy < 0 ? -dy : dy;
    int32_t nearx = ax * 16 - 8, neary = ay * 16 - 8;
    if (nearx < 0) nearx = 0;
    if (neary < 0) neary = 0;
    if (!lume_ellipse_inside(nearx, neary, rx16, ry16)) return 0;
    if (lume_ellipse_inside(ax * 16 + 8, ay * 16 + 8, rx16, ry16)) return 256;
    int32_t count = 0;
    for (int32_t sy = -6; sy <= 6; sy += 4)
        for (int32_t sx = -6; sx <= 6; sx += 4)
            count += lume_ellipse_inside(dx * 16 + sx, dy * 16 + sy, rx16, ry16);
    return count * 16;
}

static inline void lume_raster_ellipse_band(const lume_raster_surf_t *s,
                                            int32_t cx, int32_t cy,
                                            int32_t rx16, int32_t ry16,
                                            int32_t inner_rx16, int32_t inner_ry16)
{
    if (rx16 < 0 || ry16 < 0) return;
    int32_t ex = (rx16 + 15) / 16 + 1, ey = (ry16 + 15) / 16 + 1;
    int32_t x0 = cx - ex, x1 = cx + ex;
    int32_t y0 = cy - ey, y1 = cy + ey;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 >= s->w) x1 = s->w - 1;
    if (y1 >= s->h) y1 = s->h - 1;
    for (int32_t y = y0; y <= y1; y++) {
        uint16_t *row = s->px + (size_t)y * s->stride;
        for (int32_t x = x0; x <= x1; x++) {
            int32_t a = lume_ellipse_coverage(x-cx, y-cy, rx16, ry16);
            if (a && inner_rx16 > 0 && inner_ry16 > 0)
                a -= lume_ellipse_coverage(x-cx, y-cy, inner_rx16, inner_ry16);
            if (a > 0) row[x] = a >= 256 ? s->color : lume_raster_blend(s, row[x], a);
        }
    }
}

static inline void lume_raster_fill_ellipse(const lume_raster_surf_t *s,
                                            int32_t cx, int32_t cy,
                                            int32_t rx, int32_t ry)
{
    lume_raster_ellipse_band(s, cx, cy, rx * 16, ry * 16, -1, -1);
}

static inline void lume_raster_fill_circle(const lume_raster_surf_t *s,
                                           int32_t cx, int32_t cy, int32_t r)
{
    lume_raster_fill_ellipse(s, cx, cy, r, r);
}

/* Stroke width follows line/ring: hw=(width-1)/2, with one-pixel AA on
 * either edge. The inner hole vanishes once either inner radius is <=0. */
static inline void lume_raster_ellipse_ring(const lume_raster_surf_t *s,
                                            int32_t cx, int32_t cy,
                                            int32_t rx, int32_t ry, int32_t width)
{
    if (rx < 0 || ry < 0 || width < 1) return;
    int32_t hw = (width - 1) >> 1;
    lume_raster_ellipse_band(s, cx, cy,
                             (rx + hw) * 16 + 8, (ry + hw) * 16 + 8,
                             (rx - hw) * 16 - 8, (ry - hw) * 16 - 8);
}

/* ---- r48: native anti-aliased partial arc (rendering backlog #2) --------
 *
 * ctx.arc(cx, cy, r, from, to, width, color). Angles are integer degrees,
 * clockwise from +x (3 o'clock) in screen coords (y down), matching the JS
 * speedPolar()/speedAngle() convention; the arc runs in increasing angle and
 * wraps at 360. Coverage is the r47 annulus band |d - r| with the 1px feather,
 * clipped to the [from,to] wedge, plus round end caps at both ends using r47's
 * endpoint-clamped round-cap semantics, so the two seams are continuous (no
 * hard step, no gap). The angular boundary itself is a hard cut (discretised
 * to integer degrees; accepted simplification), but the caps round it off.
 *
 * All integer, no float, no per-pixel transcendental: angular membership is
 * two cross-product half-plane tests (the float-free integer equivalent of an
 * atan2 range check), and each pixel takes at most one lume_raster_isqrt —
 * reused for both the band distance and the cap distance. A full 360-degree
 * arc uses the r47 ring fast path; from == to is a round dot; width >= 2r-1
 * closes the inner hole exactly like lume_raster_ring (a filled sector/disc).
 */
#define LUME_ARC_TRIG_SHIFT 14
#define LUME_ARC_TRIG_ONE   (1 << LUME_ARC_TRIG_SHIFT)   /* 16384 = 1.0     */
/* round(sin(d degrees) * 16384), d = 0..90; cos(d) = sin(d+90) folded in. */
static const int16_t lume_arc_sin_q14[91] = {
    0, 286, 572, 857, 1143, 1428, 1713, 1997, 2280, 2563,
    2845, 3126, 3406, 3686, 3964, 4240, 4516, 4790, 5063, 5334,
    5604, 5872, 6138, 6402, 6664, 6924, 7182, 7438, 7692, 7943,
    8192, 8438, 8682, 8923, 9162, 9397, 9630, 9860, 10087, 10311,
    10531, 10749, 10963, 11174, 11381, 11585, 11786, 11982, 12176, 12365,
    12551, 12733, 12911, 13085, 13255, 13421, 13583, 13741, 13894, 14044,
    14189, 14330, 14466, 14598, 14726, 14849, 14968, 15082, 15191, 15296,
    15396, 15491, 15582, 15668, 15749, 15826, 15897, 15964, 16026, 16083,
    16135, 16182, 16225, 16262, 16294, 16322, 16344, 16362, 16374, 16382,
    16384
};

/* cos/sin of an integer degree in q14, folded from the quarter table. */
static void lume_arc_sincos(int32_t deg, int32_t *co, int32_t *si)
{
    int32_t d = deg % 360; if (d < 0) d += 360;
    int32_t dc = d + 90;  if (dc >= 360) dc -= 360;
    int32_t is, ic, qs, qc;
    if      (d  <=  90) { is = d;        qs =  1; }
    else if (d  <= 180) { is = 180 - d;  qs =  1; }
    else if (d  <= 270) { is = d - 180;  qs = -1; }
    else                { is = 360 - d;  qs = -1; }
    if      (dc <=  90) { ic = dc;       qc =  1; }
    else if (dc <= 180) { ic = 180 - dc; qc =  1; }
    else if (dc <= 270) { ic = dc - 180; qc = -1; }
    else                { ic = 360 - dc; qc = -1; }
    *si = qs * (int32_t)lume_arc_sin_q14[is];
    *co = qc * (int32_t)lume_arc_sin_q14[ic];
}

/* Is a cardinal angle `deg` inside the clockwise wedge [a, a+sweep]? */
static int lume_arc_has_angle(int32_t deg, int32_t a, int32_t sweep)
{
    int32_t rel = (deg - a) % 360; if (rel < 0) rel += 360;
    return rel <= sweep;
}

/* Coverage from a centreline distance (8.8) against half-width hw8; exactly
 * r47's line endpoint round-cap / ring feather envelope. */
static inline int32_t lume_arc_coverage(int32_t dist8, int32_t hw8)
{
    if (dist8 <= hw8) return 256;
    if (dist8 >= hw8 + 256) return 0;
    return 256 - (dist8 - hw8);
}

static void lume_raster_arc(const lume_raster_surf_t *s,
                             int32_t cx, int32_t cy, int32_t r,
                             int32_t from, int32_t to, int32_t width)
{
    if (r <= 0 || width < 1) return;
    int32_t raw = to - from;
    if (raw >= 360 || raw <= -360) {          /* full circle -> r47 ring */
        lume_raster_ring(s, cx, cy, r, width);
        return;
    }
    int32_t dot = (raw == 0);
    int32_t sweep = raw; if (sweep < 0) sweep += 360;   /* (0,360) */
    int32_t a = from % 360; if (a < 0) a += 360;

    int32_t hw = (width - 1) >> 1;
    int32_t hw8 = hw << 8;
    int32_t r_out = r + hw, r_in = r - hw;     /* band edges (integer) */
    int32_t r_in_m1 = r_in > 1 ? r_in - 1 : 0;
    int32_t r_out8 = r_out << 8, rinm8 = (r_in - 1) << 8;
    int64_t out2 = (int64_t)r_out8 * r_out8;
    int64_t outzero2 = (int64_t)((r_out + 1) << 8) * ((r_out + 1) << 8);
    int64_t in2 = r_in > 0 ? (int64_t)(r_in << 8) * (r_in << 8) : 0;
    int64_t hole2 = r_in > 1 ? (int64_t)((r_in - 1) << 8) * ((r_in - 1) << 8) : 0;
    int64_t capzero2 = (int64_t)(hw8 + 256) * (hw8 + 256);

    int32_t ca, sa, cb, sb;
    lume_arc_sincos(a, &ca, &sa);
    lume_arc_sincos(a + sweep, &cb, &sb);
    int32_t r8 = r << 8;
    /* 8.8 endpoint offsets from the centre, for the round caps. */
    int32_t eax = (int32_t)(((int64_t)r8 * ca) >> LUME_ARC_TRIG_SHIFT);
    int32_t eay = (int32_t)(((int64_t)r8 * sa) >> LUME_ARC_TRIG_SHIFT);
    int32_t ebx = (int32_t)(((int64_t)r8 * cb) >> LUME_ARC_TRIG_SHIFT);
    int32_t eby = (int32_t)(((int64_t)r8 * sb) >> LUME_ARC_TRIG_SHIFT);

    /* Tight bbox from the wedge's angular extremes, padded for the caps, then
     * clipped to the surface (bbox 先裁剪). r_in_m1 is the smallest covered
     * radius: on the side where cos/sin is negative the x/y extreme sits on
     * the INNER edge, not the outer one. */
    int32_t cmax = ca > cb ? ca : cb, cmin = ca < cb ? ca : cb;
    int32_t smax = sa > sb ? sa : sb, smin = sa < sb ? sa : sb;
    if (!dot && lume_arc_has_angle(0,   a, sweep)) cmax = LUME_ARC_TRIG_ONE;
    if (!dot && lume_arc_has_angle(180, a, sweep)) cmin = -LUME_ARC_TRIG_ONE;
    if (!dot && lume_arc_has_angle(90,  a, sweep)) smax = LUME_ARC_TRIG_ONE;
    if (!dot && lume_arc_has_angle(270, a, sweep)) smin = -LUME_ARC_TRIG_ONE;
    int32_t pad = hw + 2;
    int32_t bx0, bx1, by0, by1;
    if (dot) {
        bx0 = cx + (eax >> 8) - pad; bx1 = cx + (eax >> 8) + pad;
        by0 = cy + (eay >> 8) - pad; by1 = cy + (eay >> 8) + pad;
    } else {
        int32_t R_out = r_out + 1;
        bx0 = cx + (int32_t)(((int64_t)(cmin < 0 ? R_out : r_in_m1) * cmin) >> LUME_ARC_TRIG_SHIFT) - pad;
        bx1 = cx + (int32_t)(((int64_t)(cmax > 0 ? R_out : r_in_m1) * cmax) >> LUME_ARC_TRIG_SHIFT) + pad;
        by0 = cy + (int32_t)(((int64_t)(smin < 0 ? R_out : r_in_m1) * smin) >> LUME_ARC_TRIG_SHIFT) - pad;
        by1 = cy + (int32_t)(((int64_t)(smax > 0 ? R_out : r_in_m1) * smax) >> LUME_ARC_TRIG_SHIFT) + pad;
    }
    if (bx0 < 0) bx0 = 0;
    if (by0 < 0) by0 = 0;
    if (bx1 >= s->w) bx1 = (int32_t)s->w - 1;
    if (by1 >= s->h) by1 = (int32_t)s->h - 1;

    for (int32_t py = by0; py <= by1; py++) {
        int32_t dy = py - cy, dy8 = dy << 8;
        uint16_t *row = s->px + (size_t)py * s->stride;
        for (int32_t px = bx0; px <= bx1; px++) {
            int32_t dx = px - cx, dx8 = dx << 8;
            int32_t inside;
            if (dot) inside = 0;
            else {
                /* Integer angular membership: crossA >= 0 <=> pixel is
                 * cw-after `from` by [0,180]; crossB >= 0 <=> cw-before
                 * `to` by [0,180]. No atan2, no float, no sqrt. */
                int64_t crossA = (int64_t)ca * dy - (int64_t)sa * dx;
                int64_t crossB = (int64_t)dx * sb - (int64_t)dy * cb;
                inside = (sweep <= 180) ? (crossA >= 0 && crossB >= 0)
                                        : (crossA >= 0 || crossB >= 0);
            }
            int32_t alpha;
            if (inside) {
                /* r47 ring band coverage, bit-identical (incl. wide-disc
                 * degeneracy when r_in <= 1). One sqrt at most. */
                int64_t d2 = (int64_t)dx8 * dx8 + (int64_t)dy8 * dy8;
                if (d2 >= outzero2) continue;
                if (d2 > out2) alpha = 256 - ((int32_t)lume_raster_isqrt(d2) - r_out8);
                else if (r_in > 0 && d2 < hole2) continue;
                else if (r_in > 1 && d2 < in2) alpha = (int32_t)lume_raster_isqrt(d2) - rinm8;
                else alpha = 256;
            } else {
                /* r47 line round cap: distance to the nearer endpoint, one
                 * sqrt (min of the two squared distances), capped at hw+1. */
                int32_t fax8 = dx8 - eax, fay8 = dy8 - eay;
                int32_t fbx8 = dx8 - ebx, fby8 = dy8 - eby;
                int64_t capA = (int64_t)fax8 * fax8 + (int64_t)fay8 * fay8;
                int64_t capB = (int64_t)fbx8 * fbx8 + (int64_t)fby8 * fby8;
                int64_t cap = capA < capB ? capA : capB;
                if (cap >= capzero2) continue;
                alpha = lume_arc_coverage((int32_t)lume_raster_isqrt(cap), hw8);
            }
            if (alpha > 0) {
                uint16_t *p = row + px;
                *p = (alpha >= 256) ? s->color : lume_raster_blend(s, *p, alpha);
            }
        }
    }
}

/* ---- r81: canvas sprite blit (retained RGB565 image, roadmap P2 key) -----
 *
 * ctx.retainImage(slot, w, h, Uint16Array) uploads once (PSRAM, bridge-side,
 * LUME_OP_CANVAS_SPRITE_DEFINE); ctx.drawImage(slot, dx, dy, flip) replays a
 * clipped copy onto the canvas work buffer from C, so a sprite-heavy app pays
 * no per-pixel JS (the engine runs at ~0.5 Mops/s). Mirrors the r45 retained
 * path discipline: define owns a bounded budget, draw is a pure replay.
 *
 * Transparency is a colour key, not an alpha plane: source pixels equal to
 * 0x0000 (RGB565 pure black) are skipped, everything else is copied opaque.
 * Apps that need near-black use #000001 (RGB565 0x0001 still 3x3x1 channels,
 * visually indistinguishable on the AMOLED panel). Recorded in
 * docs/KNOWN-SIMPLIFICATIONS.md (r81).
 *
 * Coordinates may be negative or exceed the surface: the loops clip against
 * the surface like the r47 rasterisers, and sx/sy step so that the source
 * rectangle stays aligned when destination rows/columns are cut. flip
 * mirrors the source horizontally (character sprites facing left/right).
 * Row padding (stride > w) is never touched.
 */
static void lume_raster_blit(const lume_raster_surf_t *s,
                             const uint16_t *src, int32_t sw, int32_t sh,
                             int32_t dx, int32_t dy, int32_t flip)
{
    if (!src || sw < 1 || sh < 1) return;
    for (int32_t sy = 0; sy < sh; sy++) {
        int32_t py = dy + sy;
        if (py < 0 || py >= s->h) continue;
        uint16_t *row = s->px + (size_t)py * s->stride;
        const uint16_t *srow = src + (size_t)sy * sw;
        for (int32_t sx = 0; sx < sw; sx++) {
            uint16_t c = srow[flip ? sw - 1 - sx : sx];
            if (c == 0x0000) continue;          /* colour key: transparent */
            int32_t px = dx + sx;
            if (px < 0 || px >= s->w) continue;
            row[px] = c;
        }
    }
}

#endif /* LUME_RASTER_H */
