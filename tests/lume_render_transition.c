/* Host test for r291 native snapshot crossfade & RGB565 alpha/256 blending.
 * Build & run:
 *   cc -std=c11 -O2 -Wall -Wextra -Werror \
 *     -I firmware/components/lume-render/include \
 *     -I firmware/components/lume-ui-bridge/include \
 *     tests/lume_render_transition.c \
 *     firmware/components/lume-render/{lume_render,lume_render_text,lume_render_font,lume_render_fonts}.c \
 *     -o /tmp/lume_render_transition && /tmp/lume_render_transition
 */
#include "lume_render.h"
#include "lume_raster.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static uint16_t ref_blend(uint16_t overlay, uint16_t base, int32_t alpha)
{
    if (alpha <= 0) return base;
    if (alpha >= 256) return overlay;
    lume_raster_surf_t s = {0};
    lume_raster_set_color(&s, overlay);
    return lume_raster_blend(&s, base, alpha);
}

static uint16_t bswap16(uint16_t v)
{
    return (uint16_t)((v << 8) | (v >> 8));
}

static void test_blend_bit_exact(void)
{
    const uint16_t palette[] = {
        0x0000, 0xFFFF, 0xF800, 0x07E0, 0x001F, 0xFFE0, 0xF81F, 0x07FF,
        0x08E7, 0x10A2, 0x8410, 0x4208, 0xC618, 0x39E7, 0xFD20, 0x7BEF,
        0x0001, 0x0020, 0x0800, 0xF7DF, 0xA514, 0x528A, 0x1234, 0x9ABC
    };
    const size_t n = sizeof(palette) / sizeof(palette[0]);
    uint16_t base[64], over[64], out[64], out_sw[64];

    /* Exhaustive check over palette x palette x all 257 alpha values (0..256),
     * including both aligned 32-bit pairs and unaligned/odd slices. */
    for (int a = 0; a <= 256; a++) {
        for (size_t i = 0; i < n; i++) {
            for (size_t j = 0; j < n; j++) {
                base[j] = palette[i];
                over[j] = palette[j];
            }
            /* Aligned even count */
            lume_render_blend_rgb565(out, base, over, n, a);
            lume_render_blend_swap_rgb565(out_sw, base, over, n, a);
            for (size_t j = 0; j < n; j++) {
                uint16_t expect = ref_blend(over[j], base[j], a);
                assert(out[j] == expect);
                assert(out_sw[j] == bswap16(expect));
            }
            /* Black fallback (overlay == NULL) */
            lume_render_blend_rgb565(out, base, NULL, n, a);
            lume_render_blend_swap_rgb565(out_sw, base, NULL, n, a);
            for (size_t j = 0; j < n; j++) {
                uint16_t expect = ref_blend(0x0000, base[j], a);
                assert(out[j] == expect);
                assert(out_sw[j] == bswap16(expect));
            }
        }
    }

    /* Unaligned start + odd count + in-place dst==over & dst==base */
    for (size_t k = 0; k < 17; k++) {
        base[k] = palette[k % n];
        over[k] = palette[(k * 5 + 3) % n];
    }
    lume_render_blend_rgb565(out + 1, base + 1, over + 1, 15, 137);
    lume_render_blend_swap_rgb565(out_sw + 1, base + 1, over + 1, 15, 137);
    for (size_t k = 1; k < 16; k++) {
        uint16_t expect = ref_blend(over[k], base[k], 137);
        assert(out[k] == expect);
        assert(out_sw[k] == bswap16(expect));
    }
    uint16_t inplace[17];
    memcpy(inplace, over, sizeof(inplace));
    lume_render_blend_rgb565(inplace, base, inplace, 17, 137);
    for (size_t k = 0; k < 17; k++) {
        assert(inplace[k] == ref_blend(over[k], base[k], 137));
    }
    puts("PASS blend_rgb565 and blend_swap_rgb565 bit-exact to lume_raster_blend across 0..256");
}

static void test_crossfade_monotonic_no_black_valley(void)
{
    uint16_t old_red = 0xF800u;   /* R=31, G=0,  B=0 */
    uint16_t new_grn = 0x07E0u;   /* R=0,  G=63, B=0 */
    int prev_r = 32, prev_g = -1;
    for (int a = 256; a >= 0; a -= 16) {
        uint16_t px = 0;
        lume_render_blend_rgb565(&px, &new_grn, &old_red, 1, a);
        int r = (px >> 11) & 31;
        int g = (px >> 5) & 63;
        int b = px & 31;
        assert(r <= prev_r);
        assert(g >= prev_g);
        assert(b == 0);
        /* True crossfade: energy never drops to a black valley at midpoint. */
        assert(r + (g >> 1) >= 28);
        prev_r = r;
        prev_g = g;
    }
    assert(prev_r == 0 && prev_g == 63);
    puts("PASS snapshot crossfade monotonic old->new with no black valley");
}

static void test_fsm_snapshot_path(void)
{
    lume_transition_t tr;
    lume_trans_init(&tr, 200, 500);
    assert(!lume_trans_is_active(&tr));

    /* Cold-boot FIRSTFRAME in IDLE is a no-op */
    assert(lume_trans_on_firstframe(&tr, 1000000) == 0);
    assert(tr.state == LUME_TRANS_IDLE);

    /* Switch starts: snapshot captured -> immediate COVERED + HOLD_SNAP */
    int covered = lume_trans_on_cover(&tr, 2000000, 1);
    assert(covered == 1);
    assert(tr.state == LUME_TRANS_HOLD_SNAP);
    assert(lume_trans_is_active(&tr) == 1);
    assert(lume_trans_is_animating(&tr) == 0);
    assert(tr.alpha == 256 && tr.has_snapshot == 1);

    /* Holding before FIRSTFRAME does not emit frames */
    int fb = 0;
    assert(lume_trans_step(&tr, 2050000, &fb) == LUME_TRANS_STEP_HOLD_WAIT);
    assert(fb == 0 && tr.state == LUME_TRANS_HOLD_SNAP);

    /* FIRSTFRAME arrives -> REVEAL over 200 ms at 16 ms cadence */
    assert(lume_trans_on_firstframe(&tr, 2100000) == 1);
    assert(tr.state == LUME_TRANS_REVEAL);
    assert(lume_trans_is_animating(&tr) == 1);

    int prev_alpha = 257;
    int blend_frames = 0;
    lume_trans_step_t st = LUME_TRANS_STEP_NONE;
    for (int64_t t = 2108000; t <= 2350000; t += 16000) {
        st = lume_trans_step(&tr, t, &fb);
        assert(fb == 0);
        if (st == LUME_TRANS_STEP_BLEND_FRAME) {
            assert(tr.alpha > 0 && tr.alpha <= 255);
            assert(tr.alpha < prev_alpha);
            prev_alpha = tr.alpha;
            blend_frames++;
        } else if (st == LUME_TRANS_STEP_REVEAL_DONE) {
            assert(tr.alpha == 0 && tr.state == LUME_TRANS_IDLE);
            break;
        } else {
            assert(0 && "unexpected step in snapshot reveal");
        }
    }
    assert(st == LUME_TRANS_STEP_REVEAL_DONE);
    assert(blend_frames == 12); /* 8, 24, 40, ..., 184 ms -> 12 blended frames + final clean */
    assert(!lume_trans_is_active(&tr));
    puts("PASS FSM snapshot path: immediate COVERED, 12 blended frames @16ms, clean REVEAL_DONE");
}

static void test_fsm_black_fallback_path(void)
{
    lume_transition_t tr;
    lume_trans_init(&tr, 200, 500);

    /* Snapshot alloc fails -> has_snapshot=0 -> COVER_BLACK fade-in */
    int covered = lume_trans_on_cover(&tr, 1000000, 0);
    assert(covered == 0);
    assert(tr.state == LUME_TRANS_COVER_BLACK);
    assert(tr.has_snapshot == 0);
    assert(lume_trans_is_active(&tr) == 1);
    assert(lume_trans_is_animating(&tr) == 1);

    int prev_alpha = -1;
    int cover_frames = 0;
    int fb = 0;
    lume_trans_step_t st = LUME_TRANS_STEP_NONE;
    for (int64_t t = 1000000; t <= 1250000; t += 16000) {
        st = lume_trans_step(&tr, t, &fb);
        assert(fb == 0);
        if (st == LUME_TRANS_STEP_BLEND_FRAME) {
            assert(tr.alpha >= prev_alpha && tr.alpha <= 255);
            prev_alpha = tr.alpha;
            cover_frames++;
        } else if (st == LUME_TRANS_STEP_COVER_DONE) {
            assert(tr.alpha == 256 && tr.state == LUME_TRANS_HOLD_BLACK);
            break;
        } else {
            assert(0 && "unexpected step in black cover");
        }
    }
    assert(st == LUME_TRANS_STEP_COVER_DONE && cover_frames >= 12);

    /* FIRSTFRAME -> black fade-out 256 -> 0 */
    assert(lume_trans_on_firstframe(&tr, 1300000) == 1);
    int reveal_frames = 0;
    prev_alpha = 257;
    for (int64_t t = 1308000; t <= 1550000; t += 16000) {
        st = lume_trans_step(&tr, t, &fb);
        if (st == LUME_TRANS_STEP_BLEND_FRAME) {
            assert(tr.alpha < prev_alpha);
            prev_alpha = tr.alpha;
            reveal_frames++;
        } else if (st == LUME_TRANS_STEP_REVEAL_DONE) {
            assert(tr.alpha == 0 && tr.state == LUME_TRANS_IDLE);
            break;
        }
    }
    assert(st == LUME_TRANS_STEP_REVEAL_DONE && reveal_frames == 12);
    puts("PASS FSM black fallback path: fade-in -> COVER_DONE -> HOLD_BLACK -> fade-out -> IDLE");
}

static void test_fsm_500ms_timeout_and_back_to_back(void)
{
    /* 500 ms first-frame fallback timeout */
    lume_transition_t tr;
    lume_trans_init(&tr, 200, 500);
    assert(lume_trans_on_cover(&tr, 1000000, 1) == 1);
    int fb = 0;
    assert(lume_trans_step(&tr, 1499999, &fb) == LUME_TRANS_STEP_HOLD_WAIT && fb == 0);
    lume_trans_step_t st = lume_trans_step(&tr, 1500000, &fb);
    assert(fb == 1 && st == LUME_TRANS_STEP_BLEND_FRAME && tr.state == LUME_TRANS_REVEAL);
    assert(lume_trans_step(&tr, 1700000, &fb) == LUME_TRANS_STEP_REVEAL_DONE);
    assert(tr.state == LUME_TRANS_IDLE);

    /* Back-to-back switch mid-reveal */
    assert(lume_trans_on_cover(&tr, 2000000, 1) == 1);
    assert(lume_trans_on_firstframe(&tr, 2050000) == 1);
    assert(lume_trans_step(&tr, 2150000, &fb) == LUME_TRANS_STEP_BLEND_FRAME);
    assert(tr.alpha == 128);
    /* Second COVER arrives while at alpha=128 -> immediate COVERED + HOLD_SNAP */
    assert(lume_trans_on_cover(&tr, 2160000, 1) == 1);
    assert(tr.state == LUME_TRANS_HOLD_SNAP && tr.alpha == 256);
    assert(lume_trans_on_firstframe(&tr, 2200000) == 1);
    assert(lume_trans_step(&tr, 2400000, &fb) == LUME_TRANS_STEP_REVEAL_DONE);
    assert(tr.state == LUME_TRANS_IDLE);
    puts("PASS FSM 500ms fallback timeout and back-to-back mid-reveal switch");
}

static void bench_full_frame_blend(void)
{
    enum { N = 480 * 480 };
    uint16_t *base = malloc((size_t)N * 2);
    uint16_t *over = malloc((size_t)N * 2);
    uint16_t *dst  = malloc((size_t)N * 2);
    assert(base && over && dst);
    for (int i = 0; i < N; i++) {
        base[i] = 0x08E7u;
        over[i] = (i % 4 == 0) ? (uint16_t)(i & 0xFFFF) : 0x08E7u;
    }
    clock_t t0 = clock();
    for (int r = 0; r < 100; r++) {
        lume_render_blend_swap_rgb565(dst, base, over, N, 128);
    }
    double ms = 1000.0 * (clock() - t0) / CLOCKS_PER_SEC / 100.0;
    printf("BENCH host 480x480 blend_swap (75%% shared bg): %.3f ms/frame\n", ms);
    free(base); free(over); free(dst);
}

int main(void)
{
    (void)lume_raster_line;
    (void)lume_raster_arc;
    (void)lume_raster_blit;
    test_blend_bit_exact();
    test_crossfade_monotonic_no_black_valley();
    test_fsm_snapshot_path();
    test_fsm_black_fallback_path();
    test_fsm_500ms_timeout_and_back_to_back();
    bench_full_frame_blend();
    puts("ALL PASS: lume_render_transition");
    return 0;
}
