/* Host test for K6 r293 Y-X banded non-overlapping damage regions,
 * opaque occlusion subtraction, and speedometer hub-overlap bit-exactness.
 *
 * Build & run:
 *   cc -std=c11 -O2 -Wall -Wextra -Werror \
 *     -I firmware/components/lume-render/include \
 *     -I firmware/components/lume-ui-bridge/include \
 *     tests/lume_damage_band.c \
 *     firmware/components/lume-render/{lume_render,lume_render_text,lume_render_font,lume_render_fonts}.c \
 *     -lm -o /tmp/lume_damage_band && /tmp/lume_damage_band
 */
#include "lume_render.h"
#include "lume_raster.h"
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define MAT_W 128
#define MAT_H 128

static uint8_t ref_cov[MAT_W * MAT_H];
static uint8_t got_cov[MAT_W * MAT_H];

static void assert_canonical_yx(const lume_damage_bands_t *b, int32_t max_w, int32_t max_h,
                                int require_even)
{
    assert(b->count >= 0 && b->count <= LUME_DAMAGE_MAX_BANDS);
    for (int i = 0; i < b->count; i++) {
        const lume_render_dirty_t *r = &b->rects[i];
        assert(r->valid == 1);
        assert(r->x0 >= 0 && r->y0 >= 0 && r->x1 <= max_w && r->y1 <= max_h);
        assert(r->x0 < r->x1 && r->y0 < r->y1);
        if (require_even) {
            assert((r->x0 & 1) == 0 && (r->y0 & 1) == 0);
            assert((r->x1 & 1) == 0 && (r->y1 & 1) == 0);
        }
        if (i > 0) {
            const lume_render_dirty_t *p = &b->rects[i - 1];
            /* Either strictly later Y band, or same Y band strictly to the right. */
            if (r->y0 == p->y0) {
                assert(r->y1 == p->y1);
                assert(p->x1 < r->x0);
            } else {
                assert(p->y1 <= r->y0);
            }
        }
        /* Pairwise disjointness check across all pairs. */
        for (int j = i + 1; j < b->count; j++) {
            const lume_render_dirty_t *q = &b->rects[j];
            int overlaps = (r->x0 < q->x1 && r->x1 > q->x0 &&
                            r->y0 < q->y1 && r->y1 > q->y0);
            assert(!overlaps);
        }
    }
}

static uint32_t sum_damage_area(const lume_damage_t *d)
{
    uint32_t total = 0;
    for (int i = 0; i < d->count; i++) {
        const lume_render_dirty_t *r = &d->rects[i];
        if (r->valid && r->x1 > r->x0 && r->y1 > r->y0) {
            total += (uint32_t)(r->x1 - r->x0) * (uint32_t)(r->y1 - r->y0);
        }
    }
    return total;
}

static void check_geom_case(const char *name,
                            const lume_render_dirty_t *inputs, int n,
                            int expected_bands, int require_even)
{
    lume_damage_t dmg;
    lume_damage_reset(&dmg);
    memset(ref_cov, 0, sizeof(ref_cov));
    uint32_t raw_px = 0;
    for (int i = 0; i < n; i++) {
        int32_t x0 = inputs[i].x0, y0 = inputs[i].y0;
        int32_t x1 = inputs[i].x1, y1 = inputs[i].y1;
        lume_damage_add(&dmg, x0, y0, x1, y1, MAT_W, MAT_H);
        if (x0 < 0) x0 = 0;
        if (y0 < 0) y0 = 0;
        if (x1 > MAT_W) x1 = MAT_W;
        if (y1 > MAT_H) y1 = MAT_H;
        if (x0 < x1 && y0 < y1) {
            raw_px += (uint32_t)(x1 - x0) * (uint32_t)(y1 - y0);
            for (int32_t y = y0; y < y1; y++) {
                for (int32_t x = x0; x < x1; x++) {
                    ref_cov[y * MAT_W + x] = 1;
                }
            }
        }
    }

    /* Convert directly from input rects (via lume_damage_bands_add) AND via
     * lume_damage_to_bands (when dmg has not degraded) to verify exactness. */
    lume_damage_bands_t bands;
    lume_damage_bands_reset(&bands);
    for (int i = 0; i < n; i++) {
        lume_damage_bands_add(&bands, inputs[i].x0, inputs[i].y0,
                              inputs[i].x1, inputs[i].y1, MAT_W, MAT_H);
    }

    assert_canonical_yx(&bands, MAT_W, MAT_H, require_even);
    if (expected_bands >= 0) {
        assert(bands.count == expected_bands);
    }

    memset(got_cov, 0, sizeof(got_cov));
    for (int i = 0; i < bands.count; i++) {
        const lume_render_dirty_t *r = &bands.rects[i];
        for (int32_t y = r->y0; y < r->y1; y++) {
            for (int32_t x = r->x0; x < r->x1; x++) {
                got_cov[y * MAT_W + x]++;
            }
        }
    }

    uint32_t union_px = 0;
    for (int i = 0; i < MAT_W * MAT_H; i++) {
        assert(got_cov[i] == ref_cov[i]);
        union_px += ref_cov[i];
    }
    uint32_t band_px = lume_damage_bands_area(&bands);
    assert(band_px == union_px);

    /* Also test lume_damage_to_bands() from N-slot damage_t directly. */
    lume_damage_t raw_dmg;
    lume_damage_reset(&raw_dmg);
    assert(n <= LUME_DAMAGE_MAX_RECTS);
    for (int i = 0; i < n; i++) {
        raw_dmg.rects[raw_dmg.count++] = inputs[i];
    }
    lume_damage_bands_t from_dmg;
    lume_damage_to_bands(&raw_dmg, &from_dmg, MAT_W, MAT_H);
    assert(from_dmg.count == bands.count);
    for (int i = 0; i < bands.count; i++) {
        assert(from_dmg.rects[i].x0 == bands.rects[i].x0 &&
               from_dmg.rects[i].y0 == bands.rects[i].y0 &&
               from_dmg.rects[i].x1 == bands.rects[i].x1 &&
               from_dmg.rects[i].y1 == bands.rects[i].y1);
    }

    printf("CASE %-26s in=%d raw_px=%5u bands=%2d band_px=%5u saved=%4u exact_once=PASS\n",
           name, n, raw_px, bands.count, band_px,
           raw_px >= band_px ? raw_px - band_px : 0u);
}

static void test_geometric_cases(void)
{
    /* 1. Empty / zero-area / out-of-bounds */
    {
        lume_render_dirty_t in[] = {
            {10, 10, 10, 20, 1},
            {-20, -20, -2, -2, 1},
            {200, 200, 240, 240, 1},
        };
        check_geom_case("empty_and_oob", in, 3, 0, 1);
    }
    /* 2. Single rect */
    {
        lume_render_dirty_t in[] = {{10, 20, 50, 60, 1}};
        check_geom_case("single_rect", in, 1, 1, 1);
    }
    /* 3. Disjoint rects */
    {
        lume_render_dirty_t in[] = {
            {10, 10, 30, 30, 1},
            {60, 60, 90, 90, 1},
        };
        check_geom_case("disjoint_two", in, 2, 2, 1);
    }
    /* 4. Horizontally touching rects (coalesced in X) */
    {
        lume_render_dirty_t in[] = {
            {10, 20, 40, 50, 1},
            {40, 20, 80, 50, 1},
        };
        check_geom_case("touch_horizontal", in, 2, 1, 1);
    }
    /* 5. Vertically touching rects (coalesced in Y) */
    {
        lume_render_dirty_t in[] = {
            {20, 10, 60, 40, 1},
            {20, 40, 60, 80, 1},
        };
        check_geom_case("touch_vertical", in, 2, 1, 1);
    }
    /* 6. Containment (inner rect absorbed cleanly) */
    {
        lume_render_dirty_t in[] = {
            {10, 10, 90, 90, 1},
            {30, 30, 60, 60, 1},
        };
        check_geom_case("containment", in, 2, 1, 1);
    }
    /* 7. Partial diagonal corner overlap */
    {
        lume_render_dirty_t in[] = {
            {10, 10, 50, 50, 1},
            {30, 30, 70, 70, 1},
        };
        check_geom_case("diagonal_overlap", in, 2, 3, 1);
    }
    /* 8. Cross / plus overlap */
    {
        lume_render_dirty_t in[] = {
            {40, 10, 60, 90, 1},
            {10, 40, 90, 60, 1},
        };
        check_geom_case("cross_overlap", in, 2, 3, 1);
    }
    /* 9. T-shape overlap (with vertical band coalescing) */
    {
        lume_render_dirty_t in[] = {
            {10, 10, 90, 30, 1},
            {40, 20, 60, 90, 1},
        };
        check_geom_case("t_shape_overlap", in, 2, 2, 1);
    }
    /* 10. L-shaped hub overlap (24x24 shared corner) */
    {
        lume_render_dirty_t in[] = {
            {10, 80, 104, 104, 1},
            {80, 10, 104, 104, 1},
        };
        check_geom_case("l_shape_hub", in, 2, 2, 1);
    }
    /* 11. Hollow 4-rect frame (4 overlapping corners, empty interior) */
    {
        lume_render_dirty_t in[] = {
            {10, 10, 90, 26, 1},
            {10, 74, 90, 90, 1},
            {10, 10, 26, 90, 1},
            {74, 10, 90, 90, 1},
        };
        check_geom_case("hollow_frame_4rect", in, 4, 4, 1);
    }
    /* 12. 3-way overlapping staircase */
    {
        lume_render_dirty_t in[] = {
            {10, 10, 50, 40, 1},
            {30, 20, 70, 60, 1},
            {50, 40, 90, 80, 1},
        };
        check_geom_case("staircase_3rect", in, 3, 4, 1);
    }
    /* 13. Overflow (> LUME_DAMAGE_MAX_BANDS = 32) degrades cleanly to bbox */
    {
        lume_damage_bands_t b;
        lume_damage_bands_reset(&b);
        int32_t min_x = 1000, min_y = 1000, max_x = 0, max_y = 0;
        for (int k = 0; k <= LUME_DAMAGE_MAX_BANDS; k++) {
            int32_t x0 = k * 8;
            int32_t y0 = k * 8;
            int32_t x1 = x0 + 4;
            int32_t y1 = y0 + 4;
            if (x0 < min_x) min_x = x0;
            if (y0 < min_y) min_y = y0;
            if (x1 > max_x) max_x = x1;
            if (y1 > max_y) max_y = y1;
            lume_damage_bands_add(&b, x0, y0, x1, y1, 480, 480);
            if (k == LUME_DAMAGE_MAX_BANDS - 1) assert(b.count == LUME_DAMAGE_MAX_BANDS);
        }
        assert_canonical_yx(&b, 480, 480, 1);
        assert(b.count == 1);
        assert(b.rects[0].x0 == min_x && b.rects[0].y0 == min_y &&
               b.rects[0].x1 == max_x && b.rects[0].y1 == max_y);
        printf("CASE %-26s overflow>%d -> degraded to 1 bbox [%d,%d..%d,%d) PASS\n",
               "overflow_bbox_fallback", LUME_DAMAGE_MAX_BANDS,
               b.rects[0].x0, b.rects[0].y0, b.rects[0].x1, b.rects[0].y1);
    }
}

static void test_occlusion_subtraction(void)
{
    /* 1. Hole punch: subtract center from full rect -> 4 non-overlapping bands. */
    {
        lume_damage_bands_t b;
        lume_damage_bands_reset(&b);
        lume_damage_bands_add(&b, 10, 10, 90, 90, MAT_W, MAT_H);
        assert(lume_damage_bands_subtract(&b, 30, 30, 70, 70) == 1);
        assert_canonical_yx(&b, MAT_W, MAT_H, 1);
        assert(b.count == 4);
        assert(lume_damage_bands_area(&b) == 80u * 80u - 40u * 40u);
        assert(!lume_damage_bands_intersects(&b, 30, 30, 70, 70));
    }
    /* 2. Full occlusion -> 0 bands. */
    {
        lume_damage_bands_t b;
        lume_damage_bands_reset(&b);
        lume_damage_bands_add(&b, 20, 20, 60, 60, MAT_W, MAT_H);
        assert(lume_damage_bands_subtract(&b, 0, 0, 100, 100) == 1);
        assert(b.count == 0);
        assert(lume_damage_bands_area(&b) == 0);
    }
    /* 3. Dashboard page-0 occlusion geometry:
     *    canvas [40,40,440,400) (144,000 px)
     *    minus gaugeCards[0] [0,0,480,348)
     *    minus 3 tab button opaque vertical cores:
     *      [94,352,172,400), [202,352,278,400), [308,352,386,400)
     *    => 5 non-overlapping 2px-aligned bands, 9,664 px (-93.3%). */
    {
        lume_damage_bands_t b;
        lume_damage_bands_reset(&b);
        lume_damage_bands_add(&b, 40, 40, 440, 400, 480, 480);
        assert(lume_damage_bands_area(&b) == 144000u);
        assert(lume_damage_bands_subtract(&b, 0, 0, 480, 348) == 1);
        assert(b.count == 1 && lume_damage_bands_area(&b) == 20800u);
        assert(lume_damage_bands_subtract(&b, 94, 352, 172, 400) == 1);
        assert(lume_damage_bands_subtract(&b, 202, 352, 278, 400) == 1);
        assert(lume_damage_bands_subtract(&b, 308, 352, 386, 400) == 1);
        assert_canonical_yx(&b, 480, 480, 1);
        assert(b.count == 5);
        uint32_t rem = lume_damage_bands_area(&b);
        assert(rem == 9664u);
        printf("PASS dashboard_occlusion: 144000 px -> %u px (-%.1f%%, %d bands)\n",
               rem, 100.0 * (144000.0 - rem) / 144000.0, b.count);
    }
    /* 4. Conservative overflow guard on subtract: must not lose pixels if
     *    splitting would exceed LUME_DAMAGE_MAX_BANDS. */
    {
        lume_damage_bands_t b;
        lume_damage_bands_reset(&b);
        for (int k = 0; k < LUME_DAMAGE_MAX_BANDS; k++) {
            lume_damage_bands_add(&b, 0, k * 10, 480, k * 10 + 4, 480, 480);
        }
        assert(b.count == LUME_DAMAGE_MAX_BANDS);
        uint32_t before = lume_damage_bands_area(&b);
        /* Punching a hole through all 32 strips would produce 64 bands > 32 -> skipped. */
        int ok = lume_damage_bands_subtract(&b, 100, 0, 200, 480);
        assert(ok == 0);
        assert(b.count == LUME_DAMAGE_MAX_BANDS);
        assert(lume_damage_bands_area(&b) == before);
        puts("PASS subtract_overflow_conservative_guard");
    }
    /* 5. Staggered-Y disjoint pair compaction: canonical Y-X splits 2 disjoint
     *    staggered rects into 4 bands; lume_damage_bands_compact() re-joins
     *    equal-X vertical neighbours back to 2 pairwise-disjoint rects with
     *    identical pixel area and 2px alignment. */
    {
        lume_damage_bands_t b;
        lume_damage_bands_reset(&b);
        lume_damage_bands_add(&b, 100, 200, 120, 224, 480, 480);
        lume_damage_bands_add(&b, 200, 208, 220, 232, 480, 480);
        assert_canonical_yx(&b, 480, 480, 1);
        assert(b.count == 4);
        assert(lume_damage_bands_area(&b) == 960u);
        lume_damage_bands_compact(&b);
        assert(b.count == 2);
        assert(lume_damage_bands_area(&b) == 960u);
        for (int i = 0; i < b.count; i++) {
            assert((b.rects[i].x0 & 1) == 0 && (b.rects[i].y0 & 1) == 0);
            assert((b.rects[i].x1 & 1) == 0 && (b.rects[i].y1 & 1) == 0);
        }
        assert(!(b.rects[0].x0 < b.rects[1].x1 && b.rects[0].x1 > b.rects[1].x0 &&
                 b.rects[0].y0 < b.rects[1].y1 && b.rects[0].y1 > b.rects[1].y0));
        puts("PASS staggered_y_disjoint_compact: 4 bands -> 2 disjoint rects (960 px)");
    }
}

static void test_speedometer_hub_overlap(void)
{
    static uint16_t fb_full[480 * 480];
    static uint16_t fb_band[480 * 480];
    static uint16_t dial[432 * 344];
    for (int i = 0; i < 432 * 344; i++) dial[i] = (uint16_t)(0x0841u + (i & 0x1Fu));

    lume_draw_cmd_t cmds[16];
    lume_draw_list_t dlist;
    lume_render_init(&dlist, cmds, 16);
    assert(lume_render_push(&dlist, (lume_draw_cmd_t){
        .kind = LUME_DRAW_RECT, .x = 0, .y = 0, .w = 480, .h = 480, .color = 0x08A4}) == 0);
    assert(lume_render_push(&dlist, (lume_draw_cmd_t){
        .kind = LUME_DRAW_IMAGE, .x = 24, .y = 64, .w = 432, .h = 344,
        .pixels = dial, .src_w = 432, .src_h = 344}) == 0);
    assert(lume_render_push(&dlist, (lume_draw_cmd_t){
        .kind = LUME_DRAW_ARC, .x = 240, .y = 242, .w = 158, .h = 5,
        .from_deg = 135, .to_deg = 260, .color = 0x3693}) == 0);
    assert(lume_render_push(&dlist, (lume_draw_cmd_t){
        .kind = LUME_DRAW_ARC, .x = 240, .y = 242, .w = 158, .h = 5,
        .from_deg = 260, .to_deg = 343, .color = 0xFD80}) == 0);
    assert(lume_render_push(&dlist, (lume_draw_cmd_t){
        .kind = LUME_DRAW_ARC, .x = 240, .y = 242, .w = 158, .h = 5,
        .from_deg = 343, .to_deg = 45, .color = 0xFB4F}) == 0);
    assert(lume_render_push(&dlist, (lume_draw_cmd_t){
        .kind = LUME_DRAW_TEXT, .x = 144, .y = 230, .w = 192, .h = 64, .color = 0xFFFF,
        .utf8 = "142", .font = lume_font_for_size(48), .text_mode = LUME_TEXT_CLIP,
        .text_align = LUME_TEXT_CENTER}) == 0);
    assert(lume_render_push(&dlist, (lume_draw_cmd_t){
        .kind = LUME_DRAW_ROUNDED_RECT, .x = 84, .y = 352, .w = 312, .h = 48,
        .radius = 12, .color = 0x1925}) == 0);
    assert(lume_render_push(&dlist, (lume_draw_cmd_t){
        .kind = LUME_DRAW_TEXT, .x = 204, .y = 364, .w = 180, .h = 24, .color = 0xFFFF,
        .utf8 = "12.4 km", .font = &lume_font_20, .text_mode = LUME_TEXT_CLIP,
        .text_align = LUME_TEXT_RIGHT}) == 0);

    /* Speedometer variant where prev needle, curr needle, and speed readout
     * overlap at the 24x24 needle hub (x=228..252, y=230..254). */
    lume_damage_t r289_dmg;
    lume_damage_reset(&r289_dmg);
    lume_damage_add(&r289_dmg, 148, 126, 252, 254, 480, 480); /* needle prev */
    lume_damage_add(&r289_dmg, 228, 114, 260, 254, 480, 480); /* needle curr */
    lume_damage_add(&r289_dmg, 144, 230, 336, 294, 480, 480); /* readout overlapping hub */
    lume_damage_add(&r289_dmg, 204, 364, 384, 388, 480, 480); /* trip readout */
    lume_damage_align2(&r289_dmg, 480, 480);

    lume_damage_bands_t r293_bands;
    lume_damage_to_bands(&r289_dmg, &r293_bands, 480, 480);
    assert_canonical_yx(&r293_bands, 480, 480, 1);

    uint32_t r289_px = sum_damage_area(&r289_dmg);
    uint32_t r293_px = lume_damage_bands_area(&r293_bands);
    assert(r293_px < r289_px);

    /* Verify 0/3 Arcs rasterized across all non-overlapping bands. */
    lume_draw_cmd_t arcs_only[3] = {cmds[2], cmds[3], cmds[4]};
    lume_draw_list_t al;
    lume_render_init(&al, arcs_only, 3);
    al.count = 3;
    lume_render_execute_bands(&al, fb_band, 480, 480, 480, &r293_bands);
    assert(!al.dirty.valid && al.damage.count == 0);

    /* Verify bit-exact pixel equivalence against full-frame execution. */
    memset(fb_full, 0x33, sizeof(fb_full));
    lume_render_execute(&dlist, fb_full, 480, 480, 480);
    memcpy(fb_band, fb_full, sizeof(fb_full));
    for (int k = 0; k < r293_bands.count; k++) {
        const lume_render_dirty_t *clip = &r293_bands.rects[k];
        /* Corrupt target band to prove band execution completely reconstructs it. */
        for (int32_t y = clip->y0; y < clip->y1; y++) {
            lume_raster_fill_span(fb_band + (size_t)y * 480, clip->x0, clip->x1, 0xA5A5);
        }
        if (!lume_render_list_covers_opaque(&dlist, clip)) {
            for (int32_t y = clip->y0; y < clip->y1; y++) {
                lume_raster_fill_span(fb_band + (size_t)y * 480, clip->x0, clip->x1, 0x0000);
            }
        }
        lume_render_execute_clipped(&dlist, fb_band, 480, 480, 480, clip);
    }
    assert(memcmp(fb_band, fb_full, sizeof(fb_full)) == 0);

    printf("PASS speedometer_hub_overlap: r289=%u px (%d rects) -> r293=%u px (%d bands, -%.1f%%), 0/3 arcs, bit-exact\n",
           r289_px, r289_dmg.count, r293_px, r293_bands.count,
           100.0 * (double)(r289_px - r293_px) / (double)r289_px);
}

static void test_merge_windows(void)
{
    /* 1. Two close horizontal bands with small gap (80 px <= 256 px) merge to 1 window. */
    {
        lume_damage_bands_t in = {0}, out = {0};
        in.rects[0] = (lume_render_dirty_t){20, 40, 60, 60, 1};
        in.rects[1] = (lume_render_dirty_t){64, 40, 100, 60, 1};
        in.count = 2;
        lume_damage_bands_merge_windows(&in, &out, 256);
        assert(out.count == 1);
        assert(out.rects[0].x0 == 20 && out.rects[0].y0 == 40 &&
               out.rects[0].x1 == 100 && out.rects[0].y1 == 60);
    }
    /* 2. Far-apart bands (gap = 5600 px > 256 px, like invaders alien rows) stay separate. */
    {
        lume_damage_bands_t in = {0}, out = {0};
        in.rects[0] = (lume_render_dirty_t){40, 80, 440, 110, 1};
        in.rects[1] = (lume_render_dirty_t){40, 124, 440, 154, 1};
        in.count = 2;
        lume_damage_bands_merge_windows(&in, &out, 256);
        assert(out.count == 2);
    }
    /* 3. Non-overlapping guard: merging A and B must not swallow an unrelated C in between. */
    {
        lume_damage_bands_t in = {0}, out = {0};
        in.rects[0] = (lume_render_dirty_t){10, 10, 20, 20, 1};
        in.rects[1] = (lume_render_dirty_t){22, 10, 32, 20, 1};
        in.rects[2] = (lume_render_dirty_t){18, 12, 24, 18, 1};
        /* Make C strictly disjoint from A and B by shifting A/B slightly in Y */
        in.rects[0] = (lume_render_dirty_t){10, 10, 20, 16, 1};
        in.rects[1] = (lume_render_dirty_t){24, 16, 34, 22, 1};
        in.rects[2] = (lume_render_dirty_t){20, 10, 24, 16, 1}; /* touches A, in bbox of A+B */
        in.count = 3;
        lume_damage_bands_merge_windows(&in, &out, 256);
        /* Verify every output pair is strictly disjoint and covers all inputs. */
        for (int i = 0; i < out.count; i++) {
            for (int j = i + 1; j < out.count; j++) {
                const lume_render_dirty_t *a = &out.rects[i];
                const lume_render_dirty_t *b = &out.rects[j];
                assert(!(a->x0 < b->x1 && a->x1 > b->x0 && a->y0 < b->y1 && a->y1 > b->y0));
            }
        }
        for (int k = 0; k < in.count; k++) {
            int covered = 0;
            for (int i = 0; i < out.count; i++) {
                if (out.rects[i].x0 <= in.rects[k].x0 && out.rects[i].y0 <= in.rects[k].y0 &&
                    out.rects[i].x1 >= in.rects[k].x1 && out.rects[i].y1 >= in.rects[k].y1) {
                    covered = 1;
                    break;
                }
            }
            assert(covered);
        }
    }
    puts("PASS merge_windows (close-merge, invaders-gap-keep, disjoint-invariant)");
}

int main(void)
{
    (void)lume_raster_line;
    (void)lume_raster_blit;
    (void)lume_raster_arc;
    test_geometric_cases();
    test_occlusion_subtraction();
    test_speedometer_hub_overlap();
    test_merge_windows();
    puts("ALL PASS: lume_damage_band");
    return 0;
}
