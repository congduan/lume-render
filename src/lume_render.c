#include "lume_render.h"
#include "lume_raster.h"
#include <string.h>

void lume_render_draw_text(uint16_t *pixels, int32_t width, int32_t height,
                           uint32_t stride, const lume_draw_cmd_t *cmd);

void lume_damage_reset(lume_damage_t *d)
{
    if (!d) return;
    d->count = 0;
}

void lume_damage_add(lume_damage_t *d, int32_t x0, int32_t y0,
                     int32_t x1, int32_t y1, int32_t max_w, int32_t max_h)
{
    if (!d) return;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > max_w) x1 = max_w;
    if (y1 > max_h) y1 = max_h;
    if (x0 >= x1 || y0 >= y1) return;

    int merged;
    do {
        merged = 0;
        for (int i = 0; i < d->count; i++) {
            lume_render_dirty_t *r = &d->rects[i];
            if (r->x0 <= x0 && r->y0 <= y0 && r->x1 >= x1 && r->y1 >= y1) {
                return; /* already contained */
            }
            if (x0 <= r->x0 && y0 <= r->y0 && x1 >= r->x1 && y1 >= r->y1) {
                d->rects[i] = d->rects[--d->count];
                i--;
                continue;
            }
            /* Merge touching/overlapping rects only when the bounding-box union
             * adds minimal empty corner waste (<= 256 px): coalesces moving
             * sprites (oldBall + ball) and collinear strips while keeping
             * L-shaped / diagonal needle-box overlaps separate so corners stay
             * inside the arc inner hole. */
            if (x0 <= r->x1 && x1 >= r->x0 && y0 <= r->y1 && y1 >= r->y0) {
                int32_t ux0 = x0 < r->x0 ? x0 : r->x0;
                int32_t uy0 = y0 < r->y0 ? y0 : r->y0;
                int32_t ux1 = x1 > r->x1 ? x1 : r->x1;
                int32_t uy1 = y1 > r->y1 ? y1 : r->y1;
                int32_t ix0 = x0 > r->x0 ? x0 : r->x0;
                int32_t iy0 = y0 > r->y0 ? y0 : r->y0;
                int32_t ix1 = x1 < r->x1 ? x1 : r->x1;
                int32_t iy1 = y1 < r->y1 ? y1 : r->y1;
                int64_t area_i = (ix1 > ix0 && iy1 > iy0)
                                 ? (int64_t)(ix1 - ix0) * (iy1 - iy0) : 0;
                int64_t area_a = (int64_t)(x1 - x0) * (y1 - y0);
                int64_t area_b = (int64_t)(r->x1 - r->x0) * (r->y1 - r->y0);
                int64_t area_u = (int64_t)(ux1 - ux0) * (uy1 - uy0);
                int64_t waste = area_u - (area_a + area_b - area_i);
                if (waste <= 256) {
                    x0 = ux0; y0 = uy0; x1 = ux1; y1 = uy1;
                    d->rects[i] = d->rects[--d->count];
                    merged = 1;
                    break;
                }
            }
        }
    } while (merged);

    if (d->count < LUME_DAMAGE_MAX_RECTS) {
        d->rects[d->count++] = (lume_render_dirty_t){x0, y0, x1, y1, 1};
    } else {
        /* Chromium-style overflow fallback: degrade to single bounding box. */
        int32_t bx0 = x0, by0 = y0, bx1 = x1, by1 = y1;
        for (int i = 0; i < d->count; i++) {
            const lume_render_dirty_t *r = &d->rects[i];
            if (r->x0 < bx0) bx0 = r->x0;
            if (r->y0 < by0) by0 = r->y0;
            if (r->x1 > bx1) bx1 = r->x1;
            if (r->y1 > by1) by1 = r->y1;
        }
        d->rects[0] = (lume_render_dirty_t){bx0, by0, bx1, by1, 1};
        d->count = 1;
    }
}

void lume_damage_union(lume_damage_t *dst, const lume_damage_t *src,
                       int32_t max_w, int32_t max_h)
{
    if (!dst || !src) return;
    for (int i = 0; i < src->count; i++) {
        const lume_render_dirty_t *r = &src->rects[i];
        if (r->valid) lume_damage_add(dst, r->x0, r->y0, r->x1, r->y1, max_w, max_h);
    }
}

void lume_damage_align2(lume_damage_t *d, int32_t max_w, int32_t max_h)
{
    if (!d || d->count <= 0) return;
    lume_damage_t out = {0};
    for (int i = 0; i < d->count; i++) {
        const lume_render_dirty_t *r = &d->rects[i];
        if (!r->valid) continue;
        int32_t x0 = r->x0 & ~1;
        int32_t y0 = r->y0 & ~1;
        int32_t x1 = (r->x1 + 1) & ~1;
        int32_t y1 = (r->y1 + 1) & ~1;
        if (x1 > max_w) x1 = max_w;
        if (y1 > max_h) y1 = max_h;
        lume_damage_add(&out, x0, y0, x1, y1, max_w, max_h);
    }
    *d = out;
}

int lume_damage_intersects(const lume_damage_t *d, int32_t x0, int32_t y0,
                           int32_t x1, int32_t y1)
{
    if (!d || d->count <= 0) return 0;
    for (int i = 0; i < d->count; i++) {
        const lume_render_dirty_t *r = &d->rects[i];
        if (r->valid && x0 < r->x1 && x1 > r->x0 && y0 < r->y1 && y1 > r->y0)
            return 1;
    }
    return 0;
}

lume_render_dirty_t lume_damage_bounds(const lume_damage_t *d)
{
    lume_render_dirty_t b = {0};
    if (!d) return b;
    for (int i = 0; i < d->count; i++) {
        const lume_render_dirty_t *r = &d->rects[i];
        if (!r->valid) continue;
        if (!b.valid) {
            b = *r;
        } else {
            if (r->x0 < b.x0) b.x0 = r->x0;
            if (r->y0 < b.y0) b.y0 = r->y0;
            if (r->x1 > b.x1) b.x1 = r->x1;
            if (r->y1 > b.y1) b.y1 = r->y1;
        }
    }
    return b;
}

/* ---------------- K6 r293: Y-X banded non-overlapping region ---------------- */

typedef struct {
    int32_t x0, x1;
} band_span_t;

void lume_damage_bands_reset(lume_damage_bands_t *b)
{
    if (!b) return;
    b->count = 0;
}

static int bands_append_strip(lume_damage_bands_t *out,
                              int *prev_start, int *prev_count, int32_t *prev_y1,
                              int32_t y0, int32_t y1,
                              const band_span_t *spans, int m)
{
    if (m <= 0 || y0 >= y1) return 1;
    if (*prev_count == m && *prev_y1 == y0) {
        int same = 1;
        for (int k = 0; k < m; k++) {
            const lume_render_dirty_t *p = &out->rects[*prev_start + k];
            if (p->x0 != spans[k].x0 || p->x1 != spans[k].x1) {
                same = 0;
                break;
            }
        }
        if (same) {
            for (int k = 0; k < m; k++) out->rects[*prev_start + k].y1 = y1;
            *prev_y1 = y1;
            return 1;
        }
    }
    if (out->count + m > LUME_DAMAGE_MAX_BANDS) return 0;
    *prev_start = out->count;
    *prev_count = m;
    *prev_y1 = y1;
    for (int k = 0; k < m; k++) {
        out->rects[out->count++] = (lume_render_dirty_t){
            spans[k].x0, y0, spans[k].x1, y1, 1
        };
    }
    return 1;
}

static void rects_to_bands(const lume_render_dirty_t *in, int n,
                           lume_damage_bands_t *dst)
{
    dst->count = 0;
    if (n <= 0) return;
    if (n == 1) {
        dst->rects[0] = (lume_render_dirty_t){
            in[0].x0, in[0].y0, in[0].x1, in[0].y1, 1
        };
        dst->count = 1;
        return;
    }

    int32_t ys[2 * (2 * LUME_DAMAGE_MAX_BANDS)];
    int ny_raw = 0;
    int32_t bx0 = in[0].x0, by0 = in[0].y0, bx1 = in[0].x1, by1 = in[0].y1;
    for (int i = 0; i < n; i++) {
        if (in[i].x0 < bx0) bx0 = in[i].x0;
        if (in[i].y0 < by0) by0 = in[i].y0;
        if (in[i].x1 > bx1) bx1 = in[i].x1;
        if (in[i].y1 > by1) by1 = in[i].y1;
        ys[ny_raw++] = in[i].y0;
        ys[ny_raw++] = in[i].y1;
    }

    /* Insertion sort Y edges ascending and deduplicate. */
    for (int i = 1; i < ny_raw; i++) {
        int32_t v = ys[i];
        int j = i - 1;
        while (j >= 0 && ys[j] > v) {
            ys[j + 1] = ys[j];
            j--;
        }
        ys[j + 1] = v;
    }
    int ny = 0;
    for (int i = 0; i < ny_raw; i++) {
        if (ny == 0 || ys[i] != ys[ny - 1]) ys[ny++] = ys[i];
    }

    lume_damage_bands_t out;
    out.count = 0;
    int prev_start = 0, prev_count = 0;
    int32_t prev_y1 = -1;
    band_span_t xs[2 * LUME_DAMAGE_MAX_BANDS];

    for (int s = 0; s + 1 < ny; s++) {
        int32_t y0 = ys[s], y1 = ys[s + 1];
        int m_raw = 0;
        for (int i = 0; i < n; i++) {
            if (in[i].y0 <= y0 && in[i].y1 >= y1) {
                xs[m_raw++] = (band_span_t){in[i].x0, in[i].x1};
            }
        }
        if (m_raw == 0) continue;

        /* Insertion sort active X spans by x0 ascending. */
        for (int i = 1; i < m_raw; i++) {
            band_span_t v = xs[i];
            int j = i - 1;
            while (j >= 0 && xs[j].x0 > v.x0) {
                xs[j + 1] = xs[j];
                j--;
            }
            xs[j + 1] = v;
        }
        /* Merge overlapping or touching X spans within this horizontal strip. */
        int m = 0;
        for (int i = 0; i < m_raw; i++) {
            if (m > 0 && xs[i].x0 <= xs[m - 1].x1) {
                if (xs[i].x1 > xs[m - 1].x1) xs[m - 1].x1 = xs[i].x1;
            } else {
                xs[m++] = xs[i];
            }
        }

        if (!bands_append_strip(&out, &prev_start, &prev_count, &prev_y1,
                                y0, y1, xs, m)) {
            /* Overflow fallback: degrade cleanly to single enclosing bbox. */
            dst->rects[0] = (lume_render_dirty_t){bx0, by0, bx1, by1, 1};
            dst->count = 1;
            return;
        }
    }
    *dst = out;
}

static int clip_rect(lume_render_dirty_t *r, int32_t max_w, int32_t max_h)
{
    if (r->x0 < 0) r->x0 = 0;
    if (r->y0 < 0) r->y0 = 0;
    if (r->x1 > max_w) r->x1 = max_w;
    if (r->y1 > max_h) r->y1 = max_h;
    if (r->x0 >= r->x1 || r->y0 >= r->y1) return 0;
    r->valid = 1;
    return 1;
}

void lume_damage_to_bands(const lume_damage_t *src, lume_damage_bands_t *dst,
                          int32_t max_w, int32_t max_h)
{
    if (!dst) return;
    dst->count = 0;
    if (!src || src->count <= 0 || max_w <= 0 || max_h <= 0) return;
    lume_render_dirty_t in[LUME_DAMAGE_MAX_RECTS];
    int n = 0;
    for (int i = 0; i < src->count && i < LUME_DAMAGE_MAX_RECTS; i++) {
        if (!src->rects[i].valid) continue;
        lume_render_dirty_t r = src->rects[i];
        if (clip_rect(&r, max_w, max_h)) in[n++] = r;
    }
    rects_to_bands(in, n, dst);
}

void lume_damage_bands_add(lume_damage_bands_t *b, int32_t x0, int32_t y0,
                           int32_t x1, int32_t y1, int32_t max_w, int32_t max_h)
{
    if (!b || max_w <= 0 || max_h <= 0) return;
    lume_render_dirty_t nr = {x0, y0, x1, y1, 1};
    if (!clip_rect(&nr, max_w, max_h)) return;
    if (b->count <= 0) {
        b->rects[0] = nr;
        b->count = 1;
        return;
    }
    lume_render_dirty_t in[LUME_DAMAGE_MAX_BANDS + 1];
    int n = 0;
    for (int i = 0; i < b->count && i < LUME_DAMAGE_MAX_BANDS; i++) {
        lume_render_dirty_t r = b->rects[i];
        if (r.valid && clip_rect(&r, max_w, max_h)) in[n++] = r;
    }
    in[n++] = nr;
    rects_to_bands(in, n, b);
}

void lume_damage_bands_union(lume_damage_bands_t *dst,
                             const lume_damage_bands_t *src,
                             int32_t max_w, int32_t max_h)
{
    if (!dst || !src || src->count <= 0 || max_w <= 0 || max_h <= 0) return;
    if (dst->count <= 0) {
        int n = 0;
        for (int i = 0; i < src->count && i < LUME_DAMAGE_MAX_BANDS; i++) {
            lume_render_dirty_t r = src->rects[i];
            if (r.valid && clip_rect(&r, max_w, max_h)) dst->rects[n++] = r;
        }
        dst->count = n;
        return;
    }
    lume_render_dirty_t in[2 * LUME_DAMAGE_MAX_BANDS];
    int n = 0;
    for (int i = 0; i < dst->count && i < LUME_DAMAGE_MAX_BANDS; i++) {
        lume_render_dirty_t r = dst->rects[i];
        if (r.valid && clip_rect(&r, max_w, max_h)) in[n++] = r;
    }
    for (int i = 0; i < src->count && i < LUME_DAMAGE_MAX_BANDS; i++) {
        lume_render_dirty_t r = src->rects[i];
        if (r.valid && clip_rect(&r, max_w, max_h)) in[n++] = r;
    }
    rects_to_bands(in, n, dst);
}

int lume_damage_bands_intersects(const lume_damage_bands_t *b,
                                 int32_t x0, int32_t y0,
                                 int32_t x1, int32_t y1)
{
    if (!b || b->count <= 0 || x0 >= x1 || y0 >= y1) return 0;
    for (int i = 0; i < b->count; i++) {
        const lume_render_dirty_t *r = &b->rects[i];
        if (r->valid && x0 < r->x1 && x1 > r->x0 && y0 < r->y1 && y1 > r->y0)
            return 1;
    }
    return 0;
}

int lume_damage_bands_subtract(lume_damage_bands_t *b, int32_t ox0, int32_t oy0,
                               int32_t ox1, int32_t oy1)
{
    if (!b || b->count <= 0 || ox0 >= ox1 || oy0 >= oy1) return 0;
    if (!lume_damage_bands_intersects(b, ox0, oy0, ox1, oy1)) return 1;

    lume_damage_bands_t out;
    out.count = 0;
    int prev_start = 0, prev_count = 0;
    int32_t prev_y1 = -1;
    band_span_t orig[LUME_DAMAGE_MAX_BANDS];
    band_span_t cut[LUME_DAMAGE_MAX_BANDS + 1];

    int i = 0;
    while (i < b->count) {
        int32_t y0 = b->rects[i].y0;
        int32_t y1 = b->rects[i].y1;
        int j = i;
        int m_orig = 0;
        while (j < b->count && b->rects[j].y0 == y0 && b->rects[j].y1 == y1) {
            orig[m_orig++] = (band_span_t){b->rects[j].x0, b->rects[j].x1};
            j++;
        }
        i = j;

        if (y1 <= oy0 || y0 >= oy1) {
            if (!bands_append_strip(&out, &prev_start, &prev_count, &prev_y1,
                                    y0, y1, orig, m_orig)) {
                return 0;
            }
            continue;
        }

        if (y0 < oy0) {
            if (!bands_append_strip(&out, &prev_start, &prev_count, &prev_y1,
                                    y0, oy0, orig, m_orig)) {
                return 0;
            }
        }

        int32_t my0 = y0 > oy0 ? y0 : oy0;
        int32_t my1 = y1 < oy1 ? y1 : oy1;
        int m_cut = 0;
        for (int k = 0; k < m_orig; k++) {
            int32_t rx0 = orig[k].x0, rx1 = orig[k].x1;
            if (rx1 <= ox0 || rx0 >= ox1) {
                cut[m_cut++] = orig[k];
            } else {
                if (rx0 < ox0) cut[m_cut++] = (band_span_t){rx0, ox0};
                if (rx1 > ox1) cut[m_cut++] = (band_span_t){ox1, rx1};
            }
        }
        if (m_cut > 0) {
            if (!bands_append_strip(&out, &prev_start, &prev_count, &prev_y1,
                                    my0, my1, cut, m_cut)) {
                return 0;
            }
        }

        if (oy1 < y1) {
            if (!bands_append_strip(&out, &prev_start, &prev_count, &prev_y1,
                                    oy1, y1, orig, m_orig)) {
                return 0;
            }
        }
    }

    *b = out;
    return 1;
}

uint32_t lume_damage_bands_area(const lume_damage_bands_t *b)
{
    if (!b || b->count <= 0) return 0;
    uint32_t area = 0;
    for (int i = 0; i < b->count; i++) {
        const lume_render_dirty_t *r = &b->rects[i];
        if (r->valid && r->x1 > r->x0 && r->y1 > r->y0) {
            area += (uint32_t)(r->x1 - r->x0) * (uint32_t)(r->y1 - r->y0);
        }
    }
    return area;
}

lume_render_dirty_t lume_damage_bands_bounds(const lume_damage_bands_t *b)
{
    lume_render_dirty_t out = {0};
    if (!b) return out;
    for (int i = 0; i < b->count; i++) {
        const lume_render_dirty_t *r = &b->rects[i];
        if (!r->valid) continue;
        if (!out.valid) {
            out = *r;
        } else {
            if (r->x0 < out.x0) out.x0 = r->x0;
            if (r->y0 < out.y0) out.y0 = r->y0;
            if (r->x1 > out.x1) out.x1 = r->x1;
            if (r->y1 > out.y1) out.y1 = r->y1;
        }
    }
    return out;
}

void lume_damage_bands_compact(lume_damage_bands_t *b)
{
    if (!b || b->count <= 1) return;
    int merged;
    do {
        merged = 0;
        for (int i = 0; i < b->count; i++) {
            lume_render_dirty_t *a = &b->rects[i];
            for (int j = i + 1; j < b->count; j++) {
                lume_render_dirty_t *c = &b->rects[j];
                if (a->x0 == c->x0 && a->x1 == c->x1 &&
                    (a->y1 == c->y0 || c->y1 == a->y0)) {
                    if (c->y0 < a->y0) a->y0 = c->y0;
                    if (c->y1 > a->y1) a->y1 = c->y1;
                    memmove(&b->rects[j], &b->rects[j + 1],
                            (size_t)(b->count - j - 1) * sizeof(b->rects[0]));
                    b->count--;
                    merged = 1;
                    break;
                }
                if (a->y0 == c->y0 && a->y1 == c->y1 &&
                    (a->x1 == c->x0 || c->x1 == a->x0)) {
                    if (c->x0 < a->x0) a->x0 = c->x0;
                    if (c->x1 > a->x1) a->x1 = c->x1;
                    memmove(&b->rects[j], &b->rects[j + 1],
                            (size_t)(b->count - j - 1) * sizeof(b->rects[0]));
                    b->count--;
                    merged = 1;
                    break;
                }
            }
            if (merged) break;
        }
    } while (merged);
}

void lume_damage_bands_merge_windows(const lume_damage_bands_t *in,
                                     lume_damage_bands_t *out,
                                     int32_t max_waste_px)
{
    if (!out) return;
    out->count = 0;
    if (!in || in->count <= 0) return;
    for (int i = 0; i < in->count && i < LUME_DAMAGE_MAX_BANDS; i++) {
        const lume_render_dirty_t *r = &in->rects[i];
        if (r->valid && r->x1 > r->x0 && r->y1 > r->y0) {
            out->rects[out->count++] = *r;
        }
    }
    if (out->count <= 1 || max_waste_px < 0) return;

    int merged;
    do {
        merged = 0;
        int best_i = -1, best_j = -1;
        int64_t best_waste = (int64_t)max_waste_px + 1;
        lume_render_dirty_t best_u = {0};

        for (int i = 0; i < out->count; i++) {
            const lume_render_dirty_t *a = &out->rects[i];
            int64_t area_a = (int64_t)(a->x1 - a->x0) * (a->y1 - a->y0);
            for (int j = i + 1; j < out->count; j++) {
                const lume_render_dirty_t *c = &out->rects[j];
                int32_t ux0 = a->x0 < c->x0 ? a->x0 : c->x0;
                int32_t uy0 = a->y0 < c->y0 ? a->y0 : c->y0;
                int32_t ux1 = a->x1 > c->x1 ? a->x1 : c->x1;
                int32_t uy1 = a->y1 > c->y1 ? a->y1 : c->y1;
                int64_t area_c = (int64_t)(c->x1 - c->x0) * (c->y1 - c->y0);
                int64_t area_u = (int64_t)(ux1 - ux0) * (uy1 - uy0);
                int64_t waste = area_u - (area_a + area_c);
                if (waste < 0) waste = 0;
                if (waste >= best_waste) continue;

                int overlaps_other = 0;
                for (int k = 0; k < out->count; k++) {
                    if (k == i || k == j) continue;
                    const lume_render_dirty_t *o = &out->rects[k];
                    if (ux0 < o->x1 && ux1 > o->x0 && uy0 < o->y1 && uy1 > o->y0) {
                        overlaps_other = 1;
                        break;
                    }
                }
                if (overlaps_other) continue;

                best_waste = waste;
                best_i = i;
                best_j = j;
                best_u = (lume_render_dirty_t){ux0, uy0, ux1, uy1, 1};
            }
        }
        if (best_i >= 0) {
            out->rects[best_i] = best_u;
            memmove(&out->rects[best_j], &out->rects[best_j + 1],
                    (size_t)(out->count - best_j - 1) * sizeof(out->rects[0]));
            out->count--;
            merged = 1;
        }
    } while (merged);
}

void lume_render_init(lume_draw_list_t *list, lume_draw_cmd_t *storage, size_t capacity)
{
    list->items = storage; list->count = 0; list->capacity = capacity;
    list->dirty = (lume_render_dirty_t){0};
    list->damage.count = 0;
}

int lume_render_push(lume_draw_list_t *list, lume_draw_cmd_t cmd)
{
    if (list->count == list->capacity) return -1;
    list->items[list->count++] = cmd;
    return 0;
}

static void mark_dirty(lume_draw_list_t *list, int64_t x0, int64_t y0,
                       int64_t x1, int64_t y1, int32_t w, int32_t h)
{
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > w) x1 = w;
    if (y1 > h) y1 = h;
    if (x0 >= x1 || y0 >= y1) return;
    lume_render_dirty_t *d = &list->dirty;
    if (!d->valid) {
        *d = (lume_render_dirty_t){(int32_t)x0, (int32_t)y0,
                                    (int32_t)x1, (int32_t)y1, 1};
    } else {
        if (x0 < d->x0) d->x0 = (int32_t)x0;
        if (y0 < d->y0) d->y0 = (int32_t)y0;
        if (x1 > d->x1) d->x1 = (int32_t)x1;
        if (y1 > d->y1) d->y1 = (int32_t)y1;
    }
    lume_damage_add(&list->damage, (int32_t)x0, (int32_t)y0,
                    (int32_t)x1, (int32_t)y1, w, h);
}

/* Exact tight bounding box of a LUME_DRAW_ARC command (half-open [ax0, ax1) x [ay0, ay1)),
 * matching lume_raster_arc()'s angular-extreme bounds pixel-for-pixel. */
static void arc_tight_bbox(const lume_draw_cmd_t *c,
                           int64_t *ax0, int64_t *ay0, int64_t *ax1, int64_t *ay1)
{
    int32_t r = c->w, width = c->h;
    int32_t hw = (width - 1) >> 1;
    int32_t r_out = r + hw;
    int32_t raw = c->to_deg - c->from_deg;
    if (raw >= 360 || raw <= -360) {
        int64_t reach = (int64_t)r_out + 2;
        *ax0 = (int64_t)c->x - reach;
        *ay0 = (int64_t)c->y - reach;
        *ax1 = (int64_t)c->x + reach + 1;
        *ay1 = (int64_t)c->y + reach + 1;
        return;
    }
    int32_t dot = (raw == 0);
    int32_t sweep = raw; if (sweep < 0) sweep += 360;
    int32_t a = c->from_deg % 360; if (a < 0) a += 360;
    int32_t ca, sa, cb, sb;
    lume_arc_sincos(a, &ca, &sa);
    lume_arc_sincos(a + sweep, &cb, &sb);
    int32_t pad = hw + 2;
    if (dot) {
        int32_t r8 = r << 8;
        int32_t eax = (int32_t)(((int64_t)r8 * ca) >> LUME_ARC_TRIG_SHIFT);
        int32_t eay = (int32_t)(((int64_t)r8 * sa) >> LUME_ARC_TRIG_SHIFT);
        *ax0 = (int64_t)c->x + (eax >> 8) - pad;
        *ax1 = (int64_t)c->x + (eax >> 8) + pad + 1;
        *ay0 = (int64_t)c->y + (eay >> 8) - pad;
        *ay1 = (int64_t)c->y + (eay >> 8) + pad + 1;
        return;
    }
    int32_t r_in = r - hw;
    int32_t r_in_m1 = r_in > 1 ? r_in - 1 : 0;
    int32_t R_out = r_out + 1;
    int32_t cmax = ca > cb ? ca : cb, cmin = ca < cb ? ca : cb;
    int32_t smax = sa > sb ? sa : sb, smin = sa < sb ? sa : sb;
    if (lume_arc_has_angle(0,   a, sweep)) cmax = LUME_ARC_TRIG_ONE;
    if (lume_arc_has_angle(180, a, sweep)) cmin = -LUME_ARC_TRIG_ONE;
    if (lume_arc_has_angle(90,  a, sweep)) smax = LUME_ARC_TRIG_ONE;
    if (lume_arc_has_angle(270, a, sweep)) smin = -LUME_ARC_TRIG_ONE;
    *ax0 = (int64_t)c->x + (((int64_t)(cmin < 0 ? R_out : r_in_m1) * cmin) >> LUME_ARC_TRIG_SHIFT) - pad;
    *ax1 = (int64_t)c->x + (((int64_t)(cmax > 0 ? R_out : r_in_m1) * cmax) >> LUME_ARC_TRIG_SHIFT) + pad + 1;
    *ay0 = (int64_t)c->y + (((int64_t)(smin < 0 ? R_out : r_in_m1) * smin) >> LUME_ARC_TRIG_SHIFT) - pad;
    *ay1 = (int64_t)c->y + (((int64_t)(smax > 0 ? R_out : r_in_m1) * smax) >> LUME_ARC_TRIG_SHIFT) + pad + 1;
}

/* r298: bit-exact scanline span-skipping annulus ring / partial arc rasteriser.
 * Skips the empty exterior (|dx| > dx_out) and empty inner hole (|dx| <= dx_hole)
 * per scanline using two integer isqrt bounds, merges up to 4 candidate spans
 * (left/right annulus + cap A/B only on active cap rows), and steps angular
 * half-plane cross products incrementally. Mathematically bit-identical to
 * lume_raster_arc() / lume_raster_ring() in lume_raster.h, with 0 B PSRAM. */
/* Fast bit-exact floor(sqrt(v)): uses 32-bit CLZ-seeded restoring sqrt when v
 * fits in uint32_t (1 NSAU instruction on Xtensa LX7, avoiding 16-24 wasted
 * bit-shift iterations in 64-bit lume_raster_isqrt), falling back to 64-bit
 * lume_raster_isqrt for larger inputs. */
static inline int32_t arc_isqrt_fast(int64_t v)
{
    if (v <= 0) return 0;
    if ((uint64_t)v <= 0xFFFFFFFFULL) {
        uint32_t x = (uint32_t)v;
        uint32_t root = 0;
        uint32_t shift = (uint32_t)(31 - __builtin_clz(x)) & ~1u;
        uint32_t bit = 1u << shift;
        while (bit) {
            uint32_t t = root + bit;
            root >>= 1;
            if (x >= t) { x -= t; root += bit; }
            bit >>= 2;
        }
        return (int32_t)root;
    }
    return lume_raster_isqrt(v);
}

static void lume_render_ring_fast(const lume_raster_surf_t *s,
                                  int32_t cx, int32_t cy, int32_t r, int32_t width)
{
    if (r < 0 || width < 1) return;
    int32_t hw = (width - 1) >> 1;
    int32_t r_in = r - hw;
    int32_t r_out = r + hw;
    int32_t ext = r_out + 1;
    int32_t by0 = cy - ext; if (by0 < 0) by0 = 0;
    int32_t by1 = cy + ext; if (by1 >= s->h) by1 = s->h - 1;
    int32_t bx0 = cx - ext; if (bx0 < 0) bx0 = 0;
    int32_t bx1 = cx + ext; if (bx1 >= s->w) bx1 = s->w - 1;
    if (by0 > by1 || bx0 > bx1) return;

    int64_t r_out_sq = (int64_t)r_out * r_out;
    int64_t r_outzero_sq = (int64_t)(r_out + 1) * (r_out + 1);
    int64_t r_in_sq = r_in > 0 ? (int64_t)r_in * r_in : 0;
    int64_t r_hole_sq = r_in > 1 ? (int64_t)(r_in - 1) * (r_in - 1) : 0;
    int32_t rout8 = r_out << 8, rinm8 = (r_in - 1) << 8;

    for (int32_t py = by0; py <= by1; py++) {
        int32_t dy = py - cy;
        int64_t dy_sq = (int64_t)dy * dy;
        int64_t rem_out = r_outzero_sq - dy_sq;
        if (rem_out <= 0) continue;
        int32_t dx_out = arc_isqrt_fast(rem_out - 1);
        uint16_t *row = s->px + (size_t)py * s->stride;

        int32_t spans[2][2];
        int nspans = 0;
        if (r_in > 1 && dy_sq < r_hole_sq) {
            int32_t dx_hole = arc_isqrt_fast(r_hole_sq - dy_sq - 1);
            int32_t lx0 = cx - dx_out, lx1 = cx - dx_hole - 1;
            int32_t rx0 = cx + dx_hole + 1, rx1 = cx + dx_out;
            if (lx0 < bx0) lx0 = bx0;
            if (lx1 > bx1) lx1 = bx1;
            if (lx0 <= lx1) { spans[nspans][0] = lx0; spans[nspans][1] = lx1; nspans++; }
            if (rx0 < bx0) rx0 = bx0;
            if (rx1 > bx1) rx1 = bx1;
            if (rx0 <= rx1) { spans[nspans][0] = rx0; spans[nspans][1] = rx1; nspans++; }
        } else {
            int32_t x0 = cx - dx_out, x1 = cx + dx_out;
            if (x0 < bx0) x0 = bx0;
            if (x1 > bx1) x1 = bx1;
            if (x0 <= x1) { spans[nspans][0] = x0; spans[nspans][1] = x1; nspans++; }
        }

        for (int sp = 0; sp < nspans; sp++) {
            for (int32_t px = spans[sp][0]; px <= spans[sp][1]; px++) {
                int32_t dx = px - cx;
                int64_t d_sq = (int64_t)dx * dx + dy_sq;
                if (d_sq >= r_outzero_sq) continue;
                int32_t a;
                if (d_sq > r_out_sq)
                    a = 256 - (arc_isqrt_fast(d_sq << 16) - rout8);
                else if (r_in > 0 && d_sq < r_hole_sq) continue;
                else if (r_in > 1 && d_sq < r_in_sq)
                    a = arc_isqrt_fast(d_sq << 16) - rinm8;
                else
                    a = 256;
                row[px] = (a >= 256) ? s->color : lume_raster_blend(s, row[px], a);
            }
        }
    }
}

static void lume_render_arc_fast(const lume_raster_surf_t *s,
                                 int32_t cx, int32_t cy, int32_t r,
                                 int32_t from, int32_t to, int32_t width)
{
    if (r <= 0 || width < 1) return;
    int32_t raw = to - from;
    if (raw >= 360 || raw <= -360) {
        lume_render_ring_fast(s, cx, cy, r, width);
        return;
    }
    if (raw == 0) {
        lume_raster_arc(s, cx, cy, r, from, to, width);
        return;
    }

    int32_t sweep = raw; if (sweep < 0) sweep += 360;
    int32_t a = from % 360; if (a < 0) a += 360;

    int32_t hw = (width - 1) >> 1;
    int32_t hw8 = hw << 8;
    int32_t cap_lim8 = hw8 + 256;
    int32_t r_out = r + hw, r_in = r - hw;
    int32_t r_in_m1 = r_in > 1 ? r_in - 1 : 0;
    int32_t r_out8 = r_out << 8, rinm8 = (r_in - 1) << 8;
    int64_t r_out_sq = (int64_t)r_out * r_out;
    int64_t r_outzero_sq = (int64_t)(r_out + 1) * (r_out + 1);
    int64_t r_in_sq = r_in > 0 ? (int64_t)r_in * r_in : 0;
    int64_t r_hole_sq = r_in > 1 ? (int64_t)(r_in - 1) * (r_in - 1) : 0;
    int64_t capzero2 = (int64_t)cap_lim8 * cap_lim8;

    int32_t ca, sa, cb, sb;
    lume_arc_sincos(a, &ca, &sa);
    lume_arc_sincos(a + sweep, &cb, &sb);
    int32_t r8 = r << 8;
    int32_t eax = (int32_t)(((int64_t)r8 * ca) >> LUME_ARC_TRIG_SHIFT);
    int32_t eay = (int32_t)(((int64_t)r8 * sa) >> LUME_ARC_TRIG_SHIFT);
    int32_t ebx = (int32_t)(((int64_t)r8 * cb) >> LUME_ARC_TRIG_SHIFT);
    int32_t eby = (int32_t)(((int64_t)r8 * sb) >> LUME_ARC_TRIG_SHIFT);

    int32_t cmax = ca > cb ? ca : cb, cmin = ca < cb ? ca : cb;
    int32_t smax = sa > sb ? sa : sb, smin = sa < sb ? sa : sb;
    if (lume_arc_has_angle(0,   a, sweep)) cmax = LUME_ARC_TRIG_ONE;
    if (lume_arc_has_angle(180, a, sweep)) cmin = -LUME_ARC_TRIG_ONE;
    if (lume_arc_has_angle(90,  a, sweep)) smax = LUME_ARC_TRIG_ONE;
    if (lume_arc_has_angle(270, a, sweep)) smin = -LUME_ARC_TRIG_ONE;
    int32_t pad = hw + 2;
    int32_t R_out = r_out + 1;
    int32_t bx0 = cx + (int32_t)(((int64_t)(cmin < 0 ? R_out : r_in_m1) * cmin) >> LUME_ARC_TRIG_SHIFT) - pad;
    int32_t bx1 = cx + (int32_t)(((int64_t)(cmax > 0 ? R_out : r_in_m1) * cmax) >> LUME_ARC_TRIG_SHIFT) + pad;
    int32_t by0 = cy + (int32_t)(((int64_t)(smin < 0 ? R_out : r_in_m1) * smin) >> LUME_ARC_TRIG_SHIFT) - pad;
    int32_t by1 = cy + (int32_t)(((int64_t)(smax > 0 ? R_out : r_in_m1) * smax) >> LUME_ARC_TRIG_SHIFT) + pad;
    if (bx0 < 0) bx0 = 0;
    if (by0 < 0) by0 = 0;
    if (bx1 >= s->w) bx1 = (int32_t)s->w - 1;
    if (by1 >= s->h) by1 = (int32_t)s->h - 1;
    if (bx0 > bx1 || by0 > by1) return;

    int32_t cap_pad = hw + 3;
    int32_t cax0 = cx + (eax >> 8) - cap_pad, cax1 = cx + (eax >> 8) + cap_pad;
    int32_t cbx0 = cx + (ebx >> 8) - cap_pad, cbx1 = cx + (ebx >> 8) + cap_pad;

    for (int32_t py = by0; py <= by1; py++) {
        int32_t dy = py - cy;
        int32_t dy8 = dy << 8;
        int64_t dy_sq = (int64_t)dy * dy;
        int32_t spans[4][2];
        int nraw = 0;

        int64_t rem_out = r_outzero_sq - dy_sq;
        if (rem_out > 0) {
            int32_t dx_out = arc_isqrt_fast(rem_out - 1);
            if (r_in > 1 && dy_sq < r_hole_sq) {
                int32_t dx_hole = arc_isqrt_fast(r_hole_sq - dy_sq - 1);
                int32_t lx0 = cx - dx_out, lx1 = cx - dx_hole - 1;
                int32_t rx0 = cx + dx_hole + 1, rx1 = cx + dx_out;
                if (lx0 < bx0) lx0 = bx0;
                if (lx1 > bx1) lx1 = bx1;
                if (lx0 <= lx1) { spans[nraw][0] = lx0; spans[nraw][1] = lx1; nraw++; }
                if (rx0 < bx0) rx0 = bx0;
                if (rx1 > bx1) rx1 = bx1;
                if (rx0 <= rx1) { spans[nraw][0] = rx0; spans[nraw][1] = rx1; nraw++; }
            } else {
                int32_t x0 = cx - dx_out, x1 = cx + dx_out;
                if (x0 < bx0) x0 = bx0;
                if (x1 > bx1) x1 = bx1;
                if (x0 <= x1) { spans[nraw][0] = x0; spans[nraw][1] = x1; nraw++; }
            }
        }

        int32_t fay8 = dy8 - eay;
        int32_t fby8 = dy8 - eby;
        int row_has_cap = 0;
        if (fay8 > -cap_lim8 && fay8 < cap_lim8) {
            row_has_cap = 1;
            int32_t x0 = cax0 < bx0 ? bx0 : cax0;
            int32_t x1 = cax1 > bx1 ? bx1 : cax1;
            if (x0 <= x1) { spans[nraw][0] = x0; spans[nraw][1] = x1; nraw++; }
        }
        if (fby8 > -cap_lim8 && fby8 < cap_lim8) {
            row_has_cap = 1;
            int32_t x0 = cbx0 < bx0 ? bx0 : cbx0;
            int32_t x1 = cbx1 > bx1 ? bx1 : cbx1;
            if (x0 <= x1) { spans[nraw][0] = x0; spans[nraw][1] = x1; nraw++; }
        }
        if (nraw == 0) continue;

        /* Sort <=4 spans by x0 and merge overlaps so no pixel is visited twice. */
        for (int i = 1; i < nraw; i++) {
            int32_t k0 = spans[i][0], k1 = spans[i][1];
            int j = i - 1;
            while (j >= 0 && spans[j][0] > k0) {
                spans[j + 1][0] = spans[j][0];
                spans[j + 1][1] = spans[j][1];
                j--;
            }
            spans[j + 1][0] = k0;
            spans[j + 1][1] = k1;
        }
        int m = 0;
        for (int i = 0; i < nraw; i++) {
            if (m > 0 && spans[i][0] <= spans[m - 1][1] + 1) {
                if (spans[i][1] > spans[m - 1][1]) spans[m - 1][1] = spans[i][1];
            } else {
                spans[m][0] = spans[i][0];
                spans[m][1] = spans[i][1];
                m++;
            }
        }

        uint16_t *row = s->px + (size_t)py * s->stride;
        int64_t ca_dy = (int64_t)ca * dy;
        int64_t cb_dy = (int64_t)cb * dy;
        int64_t fay_sq = row_has_cap ? (int64_t)fay8 * fay8 : 0;
        int64_t fby_sq = row_has_cap ? (int64_t)fby8 * fby8 : 0;

        for (int sp = 0; sp < m; sp++) {
            int32_t sx0 = spans[sp][0], sx1 = spans[sp][1];
            int32_t dx = sx0 - cx;
            int64_t crossA = ca_dy - (int64_t)sa * dx;
            int64_t crossB = (int64_t)dx * sb - cb_dy;
            for (int32_t px = sx0; px <= sx1; px++, dx++, crossA -= sa, crossB += sb) {
                int32_t inside = (sweep <= 180) ? (crossA >= 0 && crossB >= 0)
                                                : (crossA >= 0 || crossB >= 0);
                int32_t alpha;
                if (inside) {
                    int64_t d_sq = (int64_t)dx * dx + dy_sq;
                    if (d_sq >= r_outzero_sq) continue;
                    if (d_sq > r_out_sq)
                        alpha = 256 - (arc_isqrt_fast(d_sq << 16) - r_out8);
                    else if (r_in > 0 && d_sq < r_hole_sq) continue;
                    else if (r_in > 1 && d_sq < r_in_sq)
                        alpha = arc_isqrt_fast(d_sq << 16) - rinm8;
                    else
                        alpha = 256;
                } else if (row_has_cap) {
                    int32_t dx8 = dx << 8;
                    int32_t fax8 = dx8 - eax;
                    int32_t fbx8 = dx8 - ebx;
                    int64_t capA = (int64_t)fax8 * fax8 + fay_sq;
                    int64_t capB = (int64_t)fbx8 * fbx8 + fby_sq;
                    int64_t cap = capA < capB ? capA : capB;
                    if (cap >= capzero2) continue;
                    alpha = lume_arc_coverage(arc_isqrt_fast(cap), hw8);
                } else {
                    continue;
                }
                if (alpha > 0) {
                    if (s->opacity)
                        alpha = (alpha * (int32_t)(s->opacity - 1u) + 128) >> 8;
                    if (alpha <= 0) continue;
                    row[px] = (alpha >= 256) ? s->color : lume_raster_blend(s, row[px], alpha);
                }
            }
        }
    }
}

/* r297/r307/r312: blend one RGB565A8 source pixel over an RGB565 destination
 * using the legacy 8-bit packed 5/6/5 mix (lume_raster_mix565()); A8 coverage
 * 0..255 maps straight to the 8-bit mask domain. This is NOT
 * lv_color_16_16_mix() bit-exact (see the corrected note on
 * lume_raster_mix565 in lume_raster.h); the LVGL-exact ON path is
 * lume_raster_mix565_lvgl(). */
static uint16_t blend_a8(uint16_t src, uint16_t dst, uint8_t a)
{
    return lume_raster_mix565(src, dst, a);
}

static int cmd_covers_opaque(const lume_draw_cmd_t *c,
                             int32_t cx0, int32_t cy0, int32_t cx1, int32_t cy1)
{
    if (c->opacity && c->opacity < 257u) return 0;
    if (c->has_clip &&
        (c->clip_x0 > cx0 || c->clip_y0 > cy0 ||
         c->clip_x1 < cx1 || c->clip_y1 < cy1)) {
        return 0;
    }
    if (c->kind == LUME_DRAW_RECT && c->w > 0 && c->h > 0) {
        return c->x <= cx0 && c->y <= cy0 &&
               (int64_t)c->x + c->w >= cx1 && (int64_t)c->y + c->h >= cy1;
    }
    if (c->kind == LUME_DRAW_ROUNDED_RECT && c->w > 0 && c->h > 0) {
        int32_t rad = c->radius;
        if (rad < 0) rad = 0;
        if (rad > c->w / 2) rad = c->w / 2;
        if (rad > c->h / 2) rad = c->h / 2;
        int64_t rx1 = (int64_t)c->x + c->w;
        int64_t ry1 = (int64_t)c->y + c->h;
        if (rad == 0) {
            return c->x <= cx0 && c->y <= cy0 && rx1 >= cx1 && ry1 >= cy1;
        }
        if ((int64_t)c->x + rad <= cx0 && rx1 - rad >= cx1 &&
            c->y <= cy0 && ry1 >= cy1) {
            return 1;
        }
        if (c->x <= cx0 && rx1 >= cx1 &&
            (int64_t)c->y + rad <= cy0 && ry1 - rad >= cy1) {
            return 1;
        }
        return 0;
    }
    if (c->kind == LUME_DRAW_IMAGE && c->pixels) {
        /* r297: an A8 image is translucent; it cannot hide earlier commands. */
        if (c->alpha_pixels) return 0;
        int32_t iw = c->src_w > 0 ? c->src_w : c->w;
        int32_t ih = c->src_h > 0 ? c->src_h : c->h;
        if (iw <= 0 || ih <= 0) return 0;
        return c->x <= cx0 && c->y <= cy0 &&
               (int64_t)c->x + iw >= cx1 && (int64_t)c->y + ih >= cy1;
    }
    return 0;
}

int lume_render_list_covers_opaque(const lume_draw_list_t *list,
                                   const lume_render_dirty_t *clip)
{
    if (!list || !clip || !clip->valid || clip->x0 >= clip->x1 || clip->y0 >= clip->y1)
        return 0;
    for (size_t i = list->count; i > 0; i--) {
        if (cmd_covers_opaque(&list->items[i - 1],
                              clip->x0, clip->y0, clip->x1, clip->y1)) {
            return 1;
        }
    }
    return 0;
}

static void execute_one_clip_dst(lume_draw_list_t *list, uint16_t *sub_px,
                                 int32_t width, int32_t height, uint32_t stride,
                                 int32_t cx0, int32_t cy0, int32_t cx1, int32_t cy1)
{
    /* Skip commands fully occluded by a later opaque rect/rounded-core/image. */
    size_t start = 0;
    for (size_t i = list->count; i > 0; i--) {
        if (cmd_covers_opaque(&list->items[i - 1], cx0, cy0, cx1, cy1)) {
            start = i - 1;
            break;
        }
    }

    for (size_t i = start; i < list->count; i++) {
        const lume_draw_cmd_t *c = &list->items[i];
        int32_t ex0 = cx0, ey0 = cy0, ex1 = cx1, ey1 = cy1;
        uint16_t *epx = sub_px;
        if (c->has_clip) {
            if (c->clip_x0 > ex0) ex0 = c->clip_x0;
            if (c->clip_y0 > ey0) ey0 = c->clip_y0;
            if (c->clip_x1 < ex1) ex1 = c->clip_x1;
            if (c->clip_y1 < ey1) ey1 = c->clip_y1;
            if (ex0 >= ex1 || ey0 >= ey1) continue;
            epx = sub_px + (size_t)(ey0 - cy0) * stride + (size_t)(ex0 - cx0);
        }
        int32_t ew = ex1 - ex0;
        int32_t eh = ey1 - ey0;
        lume_raster_surf_t s = {.px = epx, .w = ew, .h = eh, .stride = stride};
        s.opacity = c->opacity;
        if (c->kind == LUME_DRAW_RECT && c->w > 0 && c->h > 0) {
            int64_t x1 = (int64_t)c->x + c->w, y1 = (int64_t)c->y + c->h;
            if (c->x >= ex1 || x1 <= ex0 || c->y >= ey1 || y1 <= ey0) continue;
            lume_raster_set_color(&s, c->color);
            lume_raster_fill_rect(&s, c->x - ex0, c->y - ey0, c->w, c->h);
            mark_dirty(list, c->x > ex0 ? c->x : ex0, c->y > ey0 ? c->y : ey0,
                       x1 < ex1 ? x1 : ex1, y1 < ey1 ? y1 : ey1, width, height);
        } else if (c->kind == LUME_DRAW_ROUNDED_RECT && c->w > 0 && c->h > 0) {
            int64_t x1 = (int64_t)c->x + c->w, y1 = (int64_t)c->y + c->h;
            if (c->x >= ex1 || x1 <= ex0 || c->y >= ey1 || y1 <= ey0) continue;
            lume_raster_set_color(&s, c->color);
            lume_raster_fill_rounded_rect(&s, c->x - ex0, c->y - ey0, c->w, c->h, c->radius);
            mark_dirty(list, c->x > ex0 ? c->x : ex0, c->y > ey0 ? c->y : ey0,
                       x1 < ex1 ? x1 : ex1, y1 < ey1 ? y1 : ey1, width, height);
        } else if (c->kind == LUME_DRAW_BORDER && c->w > 0 && c->h > 0 && c->border_width > 0) {
            int64_t x1 = (int64_t)c->x + c->w, y1 = (int64_t)c->y + c->h;
            if (c->x >= ex1 || x1 <= ex0 || c->y >= ey1 || y1 <= ey0) continue;
            lume_raster_set_color(&s, c->color);
            lume_raster_draw_border(&s, c->x - ex0, c->y - ey0, c->w, c->h,
                                    c->radius, c->border_width);
            mark_dirty(list, c->x > ex0 ? c->x : ex0, c->y > ey0 ? c->y : ey0,
                       x1 < ex1 ? x1 : ex1, y1 < ey1 ? y1 : ey1, width, height);
        } else if (c->kind == LUME_DRAW_SHADOW && c->w > 0 && c->h > 0) {
            int64_t x1 = (int64_t)c->x + c->w, sy1 = (int64_t)c->y + c->h + 2;
            if (c->x >= ex1 || x1 <= ex0 || c->y >= ey1 || sy1 <= ey0) continue;
            lume_raster_set_color(&s, c->color);
            lume_raster_draw_shadow(&s, c->x - ex0, c->y - ey0, c->w, c->h, c->radius);
            mark_dirty(list, c->x > ex0 ? c->x : ex0, c->y > ey0 ? c->y : ey0,
                       x1 < ex1 ? x1 : ex1, sy1 < ey1 ? sy1 : ey1, width, height);
        } else if (c->kind == LUME_DRAW_ARC && c->w > 0 && c->h > 0) {
            int64_t ax0, ay0, ax1, ay1;
            arc_tight_bbox(c, &ax0, &ay0, &ax1, &ay1);
            if (ax0 >= ex1 || ax1 <= ex0 || ay0 >= ey1 || ay1 <= ey0) continue;
            /* O(1) inner-hole cull: if every corner of the clip rect lies strictly
             * inside the arc's empty inner hole (r_in - 2), no body or round-cap
             * pixel can intersect the clip rect. */
            int32_t hw = (c->h - 1) >> 1;
            int32_t r_in = c->w - hw;
            if (r_in > 2) {
                int64_t dx0 = (int64_t)ex0 - c->x; if (dx0 < 0) dx0 = -dx0;
                int64_t dx1 = (int64_t)(ex1 - 1) - c->x; if (dx1 < 0) dx1 = -dx1;
                int64_t dy0 = (int64_t)ey0 - c->y; if (dy0 < 0) dy0 = -dy0;
                int64_t dy1 = (int64_t)(ey1 - 1) - c->y; if (dy1 < 0) dy1 = -dy1;
                int64_t mdx = dx0 > dx1 ? dx0 : dx1;
                int64_t mdy = dy0 > dy1 ? dy0 : dy1;
                int64_t hr = (int64_t)(r_in - 2);
                if (mdx * mdx + mdy * mdy < hr * hr) continue;
            }
            lume_raster_set_color(&s, c->color);
            lume_render_arc_fast(&s, c->x - ex0, c->y - ey0, c->w, c->from_deg, c->to_deg, c->h);
            mark_dirty(list, ax0 > ex0 ? ax0 : ex0, ay0 > ey0 ? ay0 : ey0,
                       ax1 < ex1 ? ax1 : ex1, ay1 < ey1 ? ay1 : ey1, width, height);
        } else if (c->kind == LUME_DRAW_TEXT && c->utf8) {
            if (c->w > 0 && c->h > 0) {
                int64_t x1 = (int64_t)c->x + c->w, y1 = (int64_t)c->y + c->h;
                if (c->x >= ex1 || x1 <= ex0 || c->y >= ey1 || y1 <= ey0) continue;
            }
            lume_draw_cmd_t shifted = *c;
            shifted.x -= ex0;
            shifted.y -= ey0;
            lume_render_draw_text(epx, ew, eh, stride, &shifted);
            if (c->w > 0 && c->h > 0) {
                int64_t x1 = (int64_t)c->x + c->w, y1 = (int64_t)c->y + c->h;
                mark_dirty(list, c->x > ex0 ? c->x : ex0, c->y > ey0 ? c->y : ey0,
                           x1 < ex1 ? x1 : ex1, y1 < ey1 ? y1 : ey1, width, height);
            }
        } else if (c->kind == LUME_DRAW_IMAGE && c->pixels) {
            int32_t iw = c->src_w > 0 ? c->src_w : c->w;
            int32_t ih = c->src_h > 0 ? c->src_h : c->h;
            if (iw <= 0 || ih <= 0) continue;
            int32_t rx = c->x - ex0;
            int32_t ry = c->y - ey0;
            int32_t sx0 = rx < 0 ? -rx : 0;
            int32_t sy0 = ry < 0 ? -ry : 0;
            int32_t dx0 = rx + sx0;
            int32_t dy0 = ry + sy0;
            int32_t cw = iw - sx0;
            int32_t ch = ih - sy0;
            if (dx0 + cw > ew) cw = ew - dx0;
            if (dy0 + ch > eh) ch = eh - dy0;
            if (cw > 0 && ch > 0) {
                if (c->alpha_pixels || c->opacity) {
                    /* r297: RGB565A8 - colour plane then A8 plane; blend over
                     * whatever earlier commands painted into this clip. */
                    for (int32_t row = 0; row < ch; row++) {
                        const uint16_t *srow = c->pixels + (size_t)(sy0 + row) * iw + sx0;
                        const uint8_t *arow = c->alpha_pixels
                            ? c->alpha_pixels + (size_t)(sy0 + row) * iw + sx0 : NULL;
                        uint16_t *drow = epx + (size_t)(dy0 + row) * stride + dx0;
                        for (int32_t col = 0; col < cw; col++) {
                            uint8_t a = arow ? arow[col] : 255u;
                            if (c->opacity)
                                a = (uint8_t)(((uint32_t)a * (c->opacity - 1u) + 128u) >> 8);
                            if (a) drow[col] = blend_a8(srow[col], drow[col], a);
                        }
                    }
                } else {
                    for (int32_t row = 0; row < ch; row++) {
                        memcpy(epx + (size_t)(dy0 + row) * stride + dx0,
                               c->pixels + (size_t)(sy0 + row) * iw + sx0,
                               (size_t)cw * sizeof(uint16_t));
                    }
                }
                mark_dirty(list, (int64_t)ex0 + dx0, (int64_t)ey0 + dy0,
                           (int64_t)ex0 + dx0 + cw, (int64_t)ey0 + dy0 + ch, width, height);
            }
        }
    }
}

static void execute_one_clip(lume_draw_list_t *list, uint16_t *pixels,
                             int32_t width, int32_t height, uint32_t stride,
                             int32_t cx0, int32_t cy0, int32_t cx1, int32_t cy1)
{
    uint16_t *sub_px = pixels + (size_t)cy0 * stride + cx0;
    execute_one_clip_dst(list, sub_px, width, height, stride, cx0, cy0, cx1, cy1);
}

void lume_render_execute_clipped(lume_draw_list_t *list, uint16_t *pixels,
                                 int32_t width, int32_t height, uint32_t stride,
                                 const lume_render_dirty_t *clip)
{
    /* Header-only raster also defines these paths; keep strict host builds clean. */
    (void)lume_raster_line;
    (void)lume_raster_blit;
    list->dirty = (lume_render_dirty_t){0};
    list->damage.count = 0;
    if (!pixels || width <= 0 || height <= 0 || stride < (uint32_t)width) return;

    int32_t cx0 = 0, cy0 = 0, cx1 = width, cy1 = height;
    if (clip && clip->valid) {
        if (clip->x0 > cx0) cx0 = clip->x0;
        if (clip->y0 > cy0) cy0 = clip->y0;
        if (clip->x1 < cx1) cx1 = clip->x1;
        if (clip->y1 < cy1) cy1 = clip->y1;
        if (cx0 >= cx1 || cy0 >= cy1) return;
    }
    execute_one_clip(list, pixels, width, height, stride, cx0, cy0, cx1, cy1);
}

void lume_render_execute_clipped_to(lume_draw_list_t *list, uint16_t *dst,
                                    int32_t frame_w, int32_t frame_h,
                                    uint32_t dst_stride,
                                    const lume_render_dirty_t *clip)
{
    (void)lume_raster_line;
    (void)lume_raster_blit;
    list->dirty = (lume_render_dirty_t){0};
    list->damage.count = 0;
    if (!dst || frame_w <= 0 || frame_h <= 0) return;

    int32_t cx0 = 0, cy0 = 0, cx1 = frame_w, cy1 = frame_h;
    if (clip && clip->valid) {
        if (clip->x0 > cx0) cx0 = clip->x0;
        if (clip->y0 > cy0) cy0 = clip->y0;
        if (clip->x1 < cx1) cx1 = clip->x1;
        if (clip->y1 < cy1) cy1 = clip->y1;
        if (cx0 >= cx1 || cy0 >= cy1) return;
    }
    if (dst_stride < (uint32_t)(cx1 - cx0)) return;
    execute_one_clip_dst(list, dst, frame_w, frame_h, dst_stride, cx0, cy0, cx1, cy1);
}

void lume_render_execute_damage(lume_draw_list_t *list, uint16_t *pixels,
                                int32_t width, int32_t height, uint32_t stride,
                                const lume_damage_t *damage)
{
    (void)lume_raster_line;
    (void)lume_raster_blit;
    list->dirty = (lume_render_dirty_t){0};
    list->damage.count = 0;
    if (!pixels || width <= 0 || height <= 0 || stride < (uint32_t)width) return;
    if (!damage) {
        execute_one_clip(list, pixels, width, height, stride, 0, 0, width, height);
        return;
    }
    for (int i = 0; i < damage->count; i++) {
        const lume_render_dirty_t *r = &damage->rects[i];
        if (!r->valid) continue;
        int32_t cx0 = r->x0 < 0 ? 0 : r->x0;
        int32_t cy0 = r->y0 < 0 ? 0 : r->y0;
        int32_t cx1 = r->x1 > width ? width : r->x1;
        int32_t cy1 = r->y1 > height ? height : r->y1;
        if (cx0 >= cx1 || cy0 >= cy1) continue;
        execute_one_clip(list, pixels, width, height, stride, cx0, cy0, cx1, cy1);
    }
}

void lume_render_execute_bands(lume_draw_list_t *list, uint16_t *pixels,
                               int32_t width, int32_t height, uint32_t stride,
                               const lume_damage_bands_t *bands)
{
    (void)lume_raster_line;
    (void)lume_raster_blit;
    list->dirty = (lume_render_dirty_t){0};
    list->damage.count = 0;
    if (!pixels || width <= 0 || height <= 0 || stride < (uint32_t)width) return;
    if (!bands) {
        execute_one_clip(list, pixels, width, height, stride, 0, 0, width, height);
        return;
    }
    for (int i = 0; i < bands->count; i++) {
        const lume_render_dirty_t *r = &bands->rects[i];
        if (!r->valid) continue;
        int32_t cx0 = r->x0 < 0 ? 0 : r->x0;
        int32_t cy0 = r->y0 < 0 ? 0 : r->y0;
        int32_t cx1 = r->x1 > width ? width : r->x1;
        int32_t cy1 = r->y1 > height ? height : r->y1;
        if (cx0 >= cx1 || cy0 >= cy1) continue;
        execute_one_clip(list, pixels, width, height, stride, cx0, cy0, cx1, cy1);
    }
}

void lume_render_execute(lume_draw_list_t *list, uint16_t *pixels,
                         int32_t width, int32_t height, uint32_t stride)
{
    lume_render_execute_clipped(list, pixels, width, height, stride, NULL);
}

/* ---------------- r291: RGB565 alpha/256 blend + crossfade FSM ---------------- */

static inline uint16_t blend_bswap16(uint16_t v)
{
    return (uint16_t)((v << 8) | (v >> 8));
}

static inline void copy_swap_words(uint16_t *dst, const uint16_t *src, size_t count)
{
    size_t i = 0;
    if ((((uintptr_t)dst | (uintptr_t)src) & 3u) == 0) {
        uint32_t *d32 = (uint32_t *)dst;
        const uint32_t *s32 = (const uint32_t *)src;
        size_t pairs = count >> 1;
        for (size_t p = 0; p < pairs; p++) {
            uint32_t v = s32[p];
            d32[p] = ((v & 0x00FF00FFu) << 8) | ((v >> 8) & 0x00FF00FFu);
        }
        i = pairs << 1;
    }
    for (; i < count; i++) dst[i] = blend_bswap16(src[i]);
}

/* r307/r312: matches lume_raster_blend(), which routes through the legacy
 * 8-bit lume_raster_mix565(); it is NOT bit-exact to LVGL
 * lv_color_16_16_mix() (that is lume_raster_mix565_lvgl(), ON-only). */
static inline uint16_t blend_rgb565_px(uint16_t src, uint16_t dst, uint32_t a)
{
    return lume_raster_mix565(src, dst, (int32_t)a);
}

/* Specialised black overlay (src == 0x0000). */
static inline uint16_t blend_rgb565_black_px(uint16_t dst, uint32_t a)
{
    return lume_raster_mix565(0u, dst, (int32_t)a);
}

static __attribute__((noinline)) uint32_t blend_pair_slow(
    uint32_t bv, uint32_t sv, uint32_t a)
{
    if (bv == sv) return bv;
    uint16_t p0 = blend_rgb565_px((uint16_t)sv, (uint16_t)bv, a);
    uint16_t p1 = blend_rgb565_px((uint16_t)(sv >> 16), (uint16_t)(bv >> 16), a);
    return ((uint32_t)p1 << 16) | p0;
}

static __attribute__((noinline)) uint32_t blend_black_pair_slow(
    uint32_t bv, uint32_t a)
{
    uint16_t p0 = blend_rgb565_black_px((uint16_t)bv, a);
    uint16_t p1 = blend_rgb565_black_px((uint16_t)(bv >> 16), a);
    return ((uint32_t)p1 << 16) | p0;
}

static __attribute__((noinline)) uint32_t blend_swap_pair_slow(
    uint32_t bv, uint32_t sv, uint32_t a)
{
    if (bv == sv) {
        return ((bv & 0x00FF00FFu) << 8) | ((bv >> 8) & 0x00FF00FFu);
    }
    uint16_t p0 = blend_rgb565_px((uint16_t)sv, (uint16_t)bv, a);
    uint16_t p1 = blend_rgb565_px((uint16_t)(sv >> 16), (uint16_t)(bv >> 16), a);
    return ((uint32_t)blend_bswap16(p1) << 16) | blend_bswap16(p0);
}

static __attribute__((noinline)) uint32_t blend_swap_black_pair_slow(
    uint32_t bv, uint32_t a)
{
    uint16_t p0 = blend_rgb565_black_px((uint16_t)bv, a);
    uint16_t p1 = blend_rgb565_black_px((uint16_t)(bv >> 16), a);
    return ((uint32_t)blend_bswap16(p1) << 16) | blend_bswap16(p0);
}

void lume_render_blend_rgb565(uint16_t *dst, const uint16_t *base,
                              const uint16_t *overlay, size_t count,
                              int32_t alpha)
{
    if (!dst || !base || count == 0) return;
    if (alpha <= 0) {
        if (dst != base) memcpy(dst, base, count * sizeof(uint16_t));
        return;
    }
    if (alpha >= 256) {
        if (overlay) {
            if (dst != overlay) memcpy(dst, overlay, count * sizeof(uint16_t));
        } else {
            memset(dst, 0, count * sizeof(uint16_t));
        }
        return;
    }
    uint32_t a = (uint32_t)alpha;
    size_t i = 0;
    if (!overlay) {
        if ((((uintptr_t)dst | (uintptr_t)base) & 3u) == 0 && count >= 2) {
            uint32_t *d32 = (uint32_t *)dst;
            const uint32_t *b32 = (const uint32_t *)base;
            size_t pairs = count >> 1;
            uint32_t prev_bv = 0u, prev_out = 0u;
            for (size_t p = 0; p < pairs; p++) {
                uint32_t bv = b32[p];
                if (bv != prev_bv) {
                    prev_bv = bv;
                    prev_out = blend_black_pair_slow(bv, a);
                }
                d32[p] = prev_out;
            }
            i = pairs << 1;
        }
        for (; i < count; i++) dst[i] = blend_rgb565_black_px(base[i], a);
        return;
    }
    if ((((uintptr_t)dst | (uintptr_t)base | (uintptr_t)overlay) & 3u) == 0 && count >= 2) {
        uint32_t *d32 = (uint32_t *)dst;
        const uint32_t *b32 = (const uint32_t *)base;
        const uint32_t *s32 = (const uint32_t *)overlay;
        size_t pairs = count >> 1;
        uint32_t prev_bv = ~b32[0], prev_sv = s32[0], prev_out = 0u;
        for (size_t p = 0; p < pairs; p++) {
            uint32_t bv = b32[p];
            uint32_t sv = s32[p];
            if (bv != prev_bv || sv != prev_sv) {
                prev_bv = bv;
                prev_sv = sv;
                prev_out = blend_pair_slow(bv, sv, a);
            }
            d32[p] = prev_out;
        }
        i = pairs << 1;
    }
    for (; i < count; i++) dst[i] = blend_rgb565_px(overlay[i], base[i], a);
}

void lume_render_blend_swap_rgb565(uint16_t *dst_swapped, const uint16_t *base,
                                   const uint16_t *overlay, size_t count,
                                   int32_t alpha)
{
    if (!dst_swapped || !base || count == 0) return;
    if (alpha <= 0) {
        copy_swap_words(dst_swapped, base, count);
        return;
    }
    if (alpha >= 256) {
        if (overlay) copy_swap_words(dst_swapped, overlay, count);
        else memset(dst_swapped, 0, count * sizeof(uint16_t));
        return;
    }
    uint32_t a = (uint32_t)alpha;
    size_t i = 0;
    if (!overlay) {
        if ((((uintptr_t)dst_swapped | (uintptr_t)base) & 3u) == 0 && count >= 2) {
            uint32_t *o32 = (uint32_t *)dst_swapped;
            const uint32_t *b32 = (const uint32_t *)base;
            size_t pairs = count >> 1;
            uint32_t prev_bv = 0u, prev_out = 0u;
            for (size_t p = 0; p < pairs; p++) {
                uint32_t bv = b32[p];
                if (bv != prev_bv) {
                    prev_bv = bv;
                    prev_out = blend_swap_black_pair_slow(bv, a);
                }
                o32[p] = prev_out;
            }
            i = pairs << 1;
        }
        for (; i < count; i++) {
            dst_swapped[i] = blend_bswap16(blend_rgb565_black_px(base[i], a));
        }
        return;
    }
    if ((((uintptr_t)dst_swapped | (uintptr_t)base | (uintptr_t)overlay) & 3u) == 0 && count >= 2) {
        uint32_t *o32 = (uint32_t *)dst_swapped;
        const uint32_t *b32 = (const uint32_t *)base;
        const uint32_t *s32 = (const uint32_t *)overlay;
        size_t pairs = count >> 1;
        uint32_t prev_bv = ~b32[0], prev_sv = s32[0], prev_out = 0u;
        for (size_t p = 0; p < pairs; p++) {
            uint32_t bv = b32[p];
            uint32_t sv = s32[p];
            if (bv != prev_bv || sv != prev_sv) {
                prev_bv = bv;
                prev_sv = sv;
                prev_out = blend_swap_pair_slow(bv, sv, a);
            }
            o32[p] = prev_out;
        }
        i = pairs << 1;
    }
    for (; i < count; i++) {
        dst_swapped[i] = blend_bswap16(blend_rgb565_px(overlay[i], base[i], a));
    }
}

void lume_trans_init(lume_transition_t *t, int32_t duration_ms, int32_t fallback_ms)
{
    if (!t) return;
    memset(t, 0, sizeof(*t));
    t->duration_us = duration_ms > 0 ? (int64_t)duration_ms * 1000LL : 0;
    t->fallback_dur_us = fallback_ms > 0 ? (int64_t)fallback_ms * 1000LL : 500000LL;
}

int lume_trans_on_cover(lume_transition_t *t, int64_t now_us, int has_snapshot)
{
    if (!t) return 1;
    if (has_snapshot) {
        t->state = LUME_TRANS_HOLD_SNAP;
        t->has_snapshot = 1;
        t->alpha = 256;
        t->from_alpha = 256;
        t->start_us = now_us;
        t->fallback_us = now_us + t->fallback_dur_us;
        t->frames = 0;
        return 1;
    }
    if (t->state == LUME_TRANS_HOLD_SNAP || t->state == LUME_TRANS_HOLD_BLACK) {
        t->state = LUME_TRANS_HOLD_BLACK;
        t->has_snapshot = 0;
        t->alpha = 256;
        t->fallback_us = now_us + t->fallback_dur_us;
        return 1;
    }
    int32_t cur = (t->state == LUME_TRANS_IDLE) ? 0 : t->alpha;
    if (cur < 0) cur = 0;
    if (cur > 256) cur = 256;
    t->has_snapshot = 0;
    if (cur >= 256 || t->duration_us <= 0) {
        t->state = LUME_TRANS_HOLD_BLACK;
        t->alpha = 256;
        t->fallback_us = now_us + t->fallback_dur_us;
        return 1;
    }
    t->state = LUME_TRANS_COVER_BLACK;
    t->from_alpha = cur;
    t->alpha = cur;
    t->start_us = now_us;
    t->frames = 0;
    return 0;
}

int lume_trans_on_firstframe(lume_transition_t *t, int64_t now_us)
{
    if (!t || t->state == LUME_TRANS_IDLE) return 0;
    t->from_alpha = t->alpha > 0 ? t->alpha : 256;
    t->state = LUME_TRANS_REVEAL;
    t->start_us = now_us;
    t->frames = 0;
    return 1;
}

lume_trans_step_t lume_trans_step(lume_transition_t *t, int64_t now_us,
                                  int *out_fallback_fired)
{
    if (out_fallback_fired) *out_fallback_fired = 0;
    if (!t || t->state == LUME_TRANS_IDLE) return LUME_TRANS_STEP_NONE;
    if (t->state == LUME_TRANS_HOLD_SNAP || t->state == LUME_TRANS_HOLD_BLACK) {
        if (now_us < t->fallback_us) return LUME_TRANS_STEP_HOLD_WAIT;
        if (out_fallback_fired) *out_fallback_fired = 1;
        lume_trans_on_firstframe(t, now_us);
    }
    if (t->state == LUME_TRANS_COVER_BLACK) {
        int64_t elapsed = now_us - t->start_us;
        if (elapsed < 0) elapsed = 0;
        if (t->duration_us <= 0 || elapsed >= t->duration_us) {
            t->alpha = 256;
            t->state = LUME_TRANS_HOLD_BLACK;
            t->fallback_us = now_us + t->fallback_dur_us;
            return LUME_TRANS_STEP_COVER_DONE;
        }
        int32_t a = t->from_alpha +
                    (int32_t)(((int64_t)(256 - t->from_alpha) * elapsed) / t->duration_us);
        if (a < 0) a = 0;
        if (a > 255) a = 255;
        t->alpha = a;
        t->frames++;
        return LUME_TRANS_STEP_BLEND_FRAME;
    }
    if (t->state == LUME_TRANS_REVEAL) {
        int64_t elapsed = now_us - t->start_us;
        if (elapsed < 0) elapsed = 0;
        if (t->duration_us <= 0 || elapsed >= t->duration_us) {
            t->alpha = 0;
            t->state = LUME_TRANS_IDLE;
            return LUME_TRANS_STEP_REVEAL_DONE;
        }
        int32_t a = t->from_alpha -
                    (int32_t)(((int64_t)t->from_alpha * elapsed) / t->duration_us);
        if (a <= 0) {
            t->alpha = 0;
            t->state = LUME_TRANS_IDLE;
            return LUME_TRANS_STEP_REVEAL_DONE;
        }
        if (a > 255) a = 255;
        t->alpha = a;
        t->frames++;
        return LUME_TRANS_STEP_BLEND_FRAME;
    }
    return LUME_TRANS_STEP_NONE;
}
