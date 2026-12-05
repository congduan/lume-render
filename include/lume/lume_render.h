#ifndef LUME_RENDER_H
#define LUME_RENDER_H
#include <stdint.h>
#include <stddef.h>
#include "lume_render_font.h"

typedef enum { LUME_DRAW_RECT, LUME_DRAW_ROUNDED_RECT, LUME_DRAW_ARC, LUME_DRAW_TEXT,
               LUME_DRAW_IMAGE, LUME_DRAW_BORDER, LUME_DRAW_SHADOW
} lume_draw_kind_t; /* K5: retained RGB565 blit; r307: border/shadow primitives */
typedef enum { LUME_TEXT_WRAP, LUME_TEXT_CLIP, LUME_TEXT_DOTS } lume_text_mode_t;
typedef enum { LUME_TEXT_LEFT, LUME_TEXT_CENTER, LUME_TEXT_RIGHT } lume_text_align_t;
typedef struct {
    lume_draw_kind_t kind;
    int32_t x, y, w, h; /* rect bounds; arc: x/y=center, w=radius, h=stroke width */
    int32_t radius, from_deg, to_deg;
    uint16_t color;
    const char *utf8; /* caller owns until execute */
    const lume_font_t *font;
    lume_text_mode_t text_mode;
    lume_text_align_t text_align;
    /* LUME_DRAW_IMAGE source (K5): caller-owned opaque RGB565 pixels (e.g.
     * Canvas surface), copied row-by-row with clipping. Appended at the tail
     * so K1-K4 designated initialisers keep their meaning. */
    const uint16_t *pixels;
    int32_t src_w, src_h;
    /* r297: optional A8 plane for LUME_DRAW_IMAGE (RGB565A8). It is a separate
     * w*h byte plane after the colour plane, blended per pixel at execute time.
     * NULL means opaque (original memcpy path). Appended at the tail so all
     * earlier designated initialisers keep their meaning. */
    const uint8_t *alpha_pixels;
    /* 0 = legacy opaque; otherwise Q8 opacity + 1 (1 = transparent). */
    uint16_t opacity;
    /* r306: optional per-command scissor clip in frame coordinates
     * [clip_x0, clip_x1) x [clip_y0, clip_y1). 0 = unclipped (legacy). */
    int32_t clip_x0, clip_y0, clip_x1, clip_y1;
    uint8_t has_clip;
    /* r307: border stroke width for LUME_DRAW_BORDER (tail: zero-init safe). */
    int32_t border_width;
} lume_draw_cmd_t;
typedef struct { int32_t x0, y0, x1, y1; int valid; } lume_render_dirty_t;

/* K6 r289: multi-rect damage tracking (Chromium-style fixed slots with
 * containment / zero-bloat merge and overflow degradation to bounding box). */
#define LUME_DAMAGE_MAX_RECTS 8
typedef struct {
    lume_render_dirty_t rects[LUME_DAMAGE_MAX_RECTS];
    int count;
} lume_damage_t;

/* K6 r293: Y-X banded non-overlapping region (SkRegion-style scanline bands).
 * Output rects are strictly pairwise disjoint, ordered top-to-bottom by y0
 * and left-to-right by x0 within each horizontal band, with identical-x
 * adjacent vertical bands coalesced. */
#define LUME_DAMAGE_MAX_BANDS 32
typedef struct {
    lume_render_dirty_t rects[LUME_DAMAGE_MAX_BANDS];
    int count;
} lume_damage_bands_t;

typedef struct {
    lume_draw_cmd_t *items;
    size_t count, capacity;
    lume_render_dirty_t dirty;
    lume_damage_t damage;
} lume_draw_list_t;

void lume_damage_reset(lume_damage_t *d);
void lume_damage_add(lume_damage_t *d, int32_t x0, int32_t y0,
                     int32_t x1, int32_t y1, int32_t max_w, int32_t max_h);
void lume_damage_union(lume_damage_t *dst, const lume_damage_t *src,
                       int32_t max_w, int32_t max_h);
/* Align all damage rects to 2-pixel CO5300 boundaries and re-coalesce. */
void lume_damage_align2(lume_damage_t *d, int32_t max_w, int32_t max_h);
int lume_damage_intersects(const lume_damage_t *d, int32_t x0, int32_t y0,
                           int32_t x1, int32_t y1);
lume_render_dirty_t lume_damage_bounds(const lume_damage_t *d);

void lume_damage_bands_reset(lume_damage_bands_t *b);
void lume_damage_to_bands(const lume_damage_t *src, lume_damage_bands_t *dst,
                          int32_t max_w, int32_t max_h);
void lume_damage_bands_add(lume_damage_bands_t *b, int32_t x0, int32_t y0,
                           int32_t x1, int32_t y1, int32_t max_w, int32_t max_h);
int lume_damage_bands_subtract(lume_damage_bands_t *b, int32_t x0, int32_t y0,
                               int32_t x1, int32_t y1);
void lume_damage_bands_union(lume_damage_bands_t *dst,
                             const lume_damage_bands_t *src,
                             int32_t max_w, int32_t max_h);
int lume_damage_bands_intersects(const lume_damage_bands_t *b,
                                 int32_t x0, int32_t y0,
                                 int32_t x1, int32_t y1);
uint32_t lume_damage_bands_area(const lume_damage_bands_t *b);
lume_render_dirty_t lume_damage_bands_bounds(const lume_damage_bands_t *b);
/* Merge vertically/horizontally adjacent equal-edge bands in place after all
 * union/subtract ops are finished, preserving pairwise disjointness and exact
 * pixel coverage while minimising flush/clip rect count. */
void lume_damage_bands_compact(lume_damage_bands_t *b);
/* r299: coalesce nearby pairwise-disjoint bands into fewer flush windows when
 * their enclosing bounding box adds <= max_waste_px extra pixels and does not
 * overlap any other band. Preserves strict pairwise disjointness and covers
 * every input band while reducing CASET/RASET command overhead on QSPI. */
void lume_damage_bands_merge_windows(const lume_damage_bands_t *in,
                                     lume_damage_bands_t *out,
                                     int32_t max_waste_px);

void lume_render_init(lume_draw_list_t *list, lume_draw_cmd_t *storage, size_t capacity);
int lume_render_push(lume_draw_list_t *list, lume_draw_cmd_t cmd);
void lume_render_execute(lume_draw_list_t *list, uint16_t *pixels,
                         int32_t width, int32_t height, uint32_t stride);
/* K6: execute only commands intersecting `clip` (NULL or !valid = full frame),
 * clipping all raster writes to [clip->x0, clip->x1) x [clip->y0, clip->y1). */
void lume_render_execute_clipped(lume_draw_list_t *list, uint16_t *pixels,
                                 int32_t width, int32_t height, uint32_t stride,
                                 const lume_render_dirty_t *clip);
/* r299: execute commands intersecting `clip` directly into a caller-supplied
 * buffer `dst` (e.g. an internal SRAM line-stripe ring) whose origin (0, 0)
 * corresponds to (clip->x0, clip->y0) in frame coordinates and whose row
 * stride is `dst_stride` pixels (>= clip->x1 - clip->x0). Output pixels are
 * bit-exact to lume_render_execute_clipped() into a full framebuffer. */
void lume_render_execute_clipped_to(lume_draw_list_t *list, uint16_t *dst,
                                    int32_t frame_w, int32_t frame_h,
                                    uint32_t dst_stride,
                                    const lume_render_dirty_t *clip);
/* K6 r289: execute commands clipped to every rect in `damage` (NULL = full frame). */
void lume_render_execute_damage(lume_draw_list_t *list, uint16_t *pixels,
                                int32_t width, int32_t height, uint32_t stride,
                                const lume_damage_t *damage);
/* K6 r293: execute commands clipped to every non-overlapping band in `bands`. */
void lume_render_execute_bands(lume_draw_list_t *list, uint16_t *pixels,
                               int32_t width, int32_t height, uint32_t stride,
                               const lume_damage_bands_t *bands);
/* Returns 1 when an opaque draw command in `list` covers all of `clip`. */
int lume_render_list_covers_opaque(const lume_draw_list_t *list,
                                   const lume_render_dirty_t *clip);
/* K2 text blitter, used directly for canvas text (K5 option-on path). */
void lume_render_draw_text(uint16_t *pixels, int32_t width, int32_t height,
                           uint32_t stride, const lume_draw_cmd_t *cmd);
void lume_render_measure(const lume_font_t *font, const char *utf8,
                         int32_t max_width, lume_text_mode_t mode,
                         int32_t *width, int32_t *height);

/* r291: RGB565 alpha/256 compositing (bit-exact to lume_raster_blend) and
 * freestanding app-switch crossfade state machine. Compiled only when
 * CONFIG_LUME_RENDER_ENGINE=y (zero impact on OFF/LVGL builds). */
void lume_render_blend_rgb565(uint16_t *dst, const uint16_t *base,
                              const uint16_t *overlay, size_t count,
                              int32_t alpha);
void lume_render_blend_swap_rgb565(uint16_t *dst_swapped, const uint16_t *base,
                                   const uint16_t *overlay, size_t count,
                                   int32_t alpha);

typedef enum {
    LUME_TRANS_IDLE = 0,
    LUME_TRANS_COVER_BLACK, /* snapshot unavailable: fading black 0 -> 256 */
    LUME_TRANS_HOLD_SNAP,   /* snapshot captured: holding at 256 until FIRSTFRAME */
    LUME_TRANS_HOLD_BLACK,  /* black cover complete: holding at 256 until FIRSTFRAME */
    LUME_TRANS_REVEAL,      /* crossfade reveal: overlay alpha from_alpha -> 0 */
} lume_trans_state_t;

typedef enum {
    LUME_TRANS_STEP_NONE = 0,    /* idle */
    LUME_TRANS_STEP_HOLD_WAIT,   /* holding cover while waiting for FIRSTFRAME */
    LUME_TRANS_STEP_BLEND_FRAME, /* emit blended frame at t->alpha */
    LUME_TRANS_STEP_COVER_DONE,  /* black fade reached 256 -> signal COVERED */
    LUME_TRANS_STEP_REVEAL_DONE, /* reveal reached 0 -> emit clean frame & release */
} lume_trans_step_t;

typedef struct {
    lume_trans_state_t state;
    int32_t alpha;
    int32_t from_alpha;
    int64_t start_us;
    int64_t fallback_us;
    int64_t duration_us;
    int64_t fallback_dur_us;
    uint32_t frames;
    uint8_t has_snapshot;
} lume_transition_t;

void lume_trans_init(lume_transition_t *t, int32_t duration_ms, int32_t fallback_ms);
/* Returns 1 when the engine should be signalled COVERED immediately. */
int lume_trans_on_cover(lume_transition_t *t, int64_t now_us, int has_snapshot);
/* Returns 1 when a reveal started (0 if idle / cold boot). */
int lume_trans_on_firstframe(lume_transition_t *t, int64_t now_us);
lume_trans_step_t lume_trans_step(lume_transition_t *t, int64_t now_us,
                                  int *out_fallback_fired);
static inline int lume_trans_is_active(const lume_transition_t *t)
{
    return t && t->state != LUME_TRANS_IDLE;
}
static inline int lume_trans_is_animating(const lume_transition_t *t)
{
    return t && (t->state == LUME_TRANS_REVEAL || t->state == LUME_TRANS_COVER_BLACK);
}
#endif
