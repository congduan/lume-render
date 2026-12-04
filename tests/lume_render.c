/* Host prototype: cc -std=c11 -O2 -Wall -Wextra -Werror
 * -I firmware/components/lume-render/include
 * -I firmware/components/lume-ui-bridge/include
 * tests/lume_render.c firmware/components/lume-render/{lume_render,lume_render_text,lume_render_font,lume_render_fonts}.c
 * -o /tmp/lume_render
 */
#include "lume_render.h"
#include "lume_raster.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#define W 64
#define H 64
#define S 68
static uint16_t got[S * H], ref[S * H];

static void direct(lume_draw_cmd_t c)
{
    lume_raster_surf_t s = {.px=ref, .w=W, .h=H, .stride=S};
    lume_raster_set_color(&s, c.color);
    if (c.kind == LUME_DRAW_RECT) lume_raster_fill_rect(&s,c.x,c.y,c.w,c.h);
    if (c.kind == LUME_DRAW_ROUNDED_RECT)
        lume_raster_fill_rounded_rect(&s,c.x,c.y,c.w,c.h,c.radius);
    if (c.kind == LUME_DRAW_ARC)
        lume_raster_arc(&s,c.x,c.y,c.w,c.from_deg,c.to_deg,c.h);
}

int main(void)
{
    (void)lume_raster_line;
    (void)lume_raster_blit;
    lume_draw_cmd_t cmds[200];
    lume_draw_list_t list;
    lume_render_init(&list, cmds, 200);
    for (int i=0;i<S*H;i++) got[i]=ref[i]=0x1357;
    lume_draw_cmd_t a={.kind=LUME_DRAW_RECT,.x=-3,.y=2,.w=12,.h=9,.color=0xffff};
    lume_draw_cmd_t b={.kind=LUME_DRAW_ROUNDED_RECT,.x=45,.y=49,.w=24,.h=20,.radius=7,.color=0xf800};
    lume_draw_cmd_t c={.kind=LUME_DRAW_ARC,.x=31,.y=30,.w=17,.h=4,.from_deg=30,.to_deg=280,.color=0x07e0};
    assert(lume_render_push(&list,a)==0 && lume_render_push(&list,b)==0 && lume_render_push(&list,c)==0);
    direct(a); direct(b); direct(c);
    lume_render_execute(&list,got,W,H,S);
    assert(memcmp(got,ref,sizeof(got))==0);
    assert(list.dirty.valid && list.dirty.x0==0 && list.dirty.y0==2 &&
           list.dirty.x1==W && list.dirty.y1==H);
    puts("PASS rect/rounded/arc pixel-identical to direct raster, stride intact, dirty union clipped");
    for (int i=0;i<100;i++) {
        cmds[i]=(lume_draw_cmd_t){.kind=LUME_DRAW_RECT,.x=i%50,.y=i%40,.w=10,.h=8,.color=0xffff};
        cmds[100+i]=(lume_draw_cmd_t){.kind=LUME_DRAW_ARC,.x=32,.y=32,.w=8+i%15,.h=2,
            .from_deg=0,.to_deg=180,.color=0x07e0};
    }
    list.count=200;
    clock_t start=clock();
    for (int n=0;n<100;n++) lume_render_execute(&list,got,W,H,S);
    double ms=1000.0*(clock()-start)/CLOCKS_PER_SEC;
    printf("BENCH 100 rect + 100 arc x100: %.3f ms, %.1f ops/ms (host CPU)\n",
           ms,ms>0?20000.0/ms:0.0);
    assert(lume_render_push(&list,a)==-1);
    puts("PASS fixed-capacity overflow rejected");

    /* K6: clipped execution bit-for-bit equivalence across rect, rounded rect,
     * arc (incl. inner-hole cull), text, and image blit. */
    {
        static uint16_t img[32 * 24];
        for (int i = 0; i < 32 * 24; i++) img[i] = (uint16_t)(0x1000u + (i * 37u));
        lume_draw_cmd_t scene[8];
        lume_draw_list_t slist;
        lume_render_init(&slist, scene, 8);
        assert(lume_render_push(&slist, (lume_draw_cmd_t){
            .kind=LUME_DRAW_RECT, .x=0, .y=0, .w=W, .h=H, .color=0x0841}) == 0);
        assert(lume_render_push(&slist, (lume_draw_cmd_t){
            .kind=LUME_DRAW_ROUNDED_RECT, .x=4, .y=6, .w=56, .h=52, .radius=10, .color=0x1925}) == 0);
        assert(lume_render_push(&slist, (lume_draw_cmd_t){
            .kind=LUME_DRAW_IMAGE, .x=16, .y=18, .w=32, .h=24, .pixels=img, .src_w=32, .src_h=24}) == 0);
        assert(lume_render_push(&slist, (lume_draw_cmd_t){
            .kind=LUME_DRAW_ARC, .x=32, .y=32, .w=26, .h=5, .from_deg=135, .to_deg=45, .color=0x3693}) == 0);
        assert(lume_render_push(&slist, (lume_draw_cmd_t){
            .kind=LUME_DRAW_TEXT, .x=8, .y=22, .w=48, .h=20, .color=0xFFFF,
            .utf8="LUME", .font=&lume_font_14, .text_mode=LUME_TEXT_CLIP,
            .text_align=LUME_TEXT_CENTER}) == 0);

        for (int i = 0; i < S * H; i++) ref[i] = got[i] = 0x5A5A;
        lume_render_execute(&slist, ref, W, H, S);

        /* Render the identical draw list in disjoint 16x16 tiles. */
        for (int ty = 0; ty < H; ty += 16) {
            for (int tx = 0; tx < W; tx += 16) {
                lume_render_dirty_t tile = {tx, ty, tx + 16, ty + 16, 1};
                lume_render_execute_clipped(&slist, got, W, H, S, &tile);
                assert(!slist.dirty.valid ||
                       (slist.dirty.x0 >= tx && slist.dirty.y0 >= ty &&
                        slist.dirty.x1 <= tx + 16 && slist.dirty.y1 <= ty + 16));
            }
        }
        assert(memcmp(got, ref, sizeof(got)) == 0);

        /* Inner-hole arc cull: clip strictly inside r_in-2 must skip arc. */
        lume_draw_cmd_t only_arc[1] = {{
            .kind=LUME_DRAW_ARC, .x=32, .y=32, .w=26, .h=5,
            .from_deg=135, .to_deg=45, .color=0xF800
        }};
        lume_draw_list_t alist;
        lume_render_init(&alist, only_arc, 1);
        alist.count = 1;
        lume_render_dirty_t hole = {24, 24, 40, 40, 1};
        lume_render_execute_clipped(&alist, got, W, H, S, &hole);
        assert(!alist.dirty.valid);
        assert(memcmp(got, ref, sizeof(got)) == 0);
        puts("PASS clipped tiled render bit-identical to full-frame, arc inner-hole cull exact");
    }

    /* K6 host M3-style microbenchmark: speedometer-like 480x480 scene,
     * full-frame execute vs 120x90 dirty-rect clipped execute. */
    {
        static uint16_t fb_full[480 * 480], fb_dirty[480 * 480], dial[432 * 344];
        memset(dial, 0x12, sizeof(dial));
        lume_draw_cmd_t cmds480[16];
        lume_draw_list_t dlist;
        lume_render_init(&dlist, cmds480, 16);
        assert(lume_render_push(&dlist, (lume_draw_cmd_t){
            .kind=LUME_DRAW_RECT, .x=0, .y=0, .w=480, .h=480, .color=0x08A4}) == 0);
        assert(lume_render_push(&dlist, (lume_draw_cmd_t){
            .kind=LUME_DRAW_IMAGE, .x=24, .y=64, .w=432, .h=344,
            .pixels=dial, .src_w=432, .src_h=344}) == 0);
        assert(lume_render_push(&dlist, (lume_draw_cmd_t){
            .kind=LUME_DRAW_ARC, .x=240, .y=242, .w=158, .h=5,
            .from_deg=135, .to_deg=270, .color=0x3693}) == 0);
        assert(lume_render_push(&dlist, (lume_draw_cmd_t){
            .kind=LUME_DRAW_ARC, .x=240, .y=242, .w=158, .h=5,
            .from_deg=270, .to_deg=345, .color=0xFD80}) == 0);
        assert(lume_render_push(&dlist, (lume_draw_cmd_t){
            .kind=LUME_DRAW_ARC, .x=240, .y=242, .w=158, .h=5,
            .from_deg=345, .to_deg=45, .color=0xFB4F}) == 0);
        assert(lume_render_push(&dlist, (lume_draw_cmd_t){
            .kind=LUME_DRAW_TEXT, .x=180, .y=20, .w=120, .h=24, .color=0xFFFF,
            .utf8="SPEED", .font=&lume_font_20, .text_mode=LUME_TEXT_CLIP,
            .text_align=LUME_TEXT_CENTER}) == 0);
        lume_render_dirty_t needle = {180, 190, 300, 280, 1};
        lume_render_execute(&dlist, fb_full, 480, 480, 480);
        memcpy(fb_dirty, fb_full, sizeof(fb_full));
        lume_render_execute_clipped(&dlist, fb_dirty, 480, 480, 480, &needle);
        assert(memcmp(fb_dirty, fb_full, sizeof(fb_full)) == 0);

        clock_t t0 = clock();
        for (int n = 0; n < 40; n++) lume_render_execute(&dlist, fb_full, 480, 480, 480);
        double full_ms = 1000.0 * (clock() - t0) / CLOCKS_PER_SEC / 40.0;
        clock_t t1 = clock();
        for (int n = 0; n < 400; n++)
            lume_render_execute_clipped(&dlist, fb_dirty, 480, 480, 480, &needle);
        double dirty_ms = 1000.0 * (clock() - t1) / CLOCKS_PER_SEC / 400.0;
        printf("BENCH host 480x480 speedometer-like: full=%.3f ms/frame, dirty(120x90)=%.4f ms/frame (%.1fx faster)\n",
               full_ms, dirty_ms, dirty_ms > 0 ? full_ms / dirty_ms : 0.0);

        /* K6 r289: multi-rect damage tracking unit tests (merge, L-shape non-merge,
         * containment, 8-slot overflow -> bbox degradation, align2, bounds). */
        {
            lume_damage_t dmg;
            lume_damage_reset(&dmg);
            /* Empty/out-of-bounds ignored */
            lume_damage_add(&dmg, 10, 10, 10, 20, 480, 480);
            lume_damage_add(&dmg, -50, -50, -10, -10, 480, 480);
            assert(dmg.count == 0);
            /* Containment: inner rect absorbed */
            lume_damage_add(&dmg, 10, 10, 50, 50, 480, 480);
            lume_damage_add(&dmg, 20, 20, 40, 40, 480, 480);
            assert(dmg.count == 1 && dmg.rects[0].x0 == 10 && dmg.rects[0].x1 == 50);
            /* Outer rect absorbs inner */
            lume_damage_add(&dmg, 5, 5, 60, 60, 480, 480);
            assert(dmg.count == 1 && dmg.rects[0].x0 == 5 && dmg.rects[0].x1 == 60);
            /* Adjacent equal-height strips merge with zero bloat */
            lume_damage_add(&dmg, 60, 5, 100, 60, 480, 480);
            assert(dmg.count == 1 && dmg.rects[0].x0 == 5 && dmg.rects[0].x1 == 100);
            /* Disjoint rects stay separate */
            lume_damage_add(&dmg, 200, 200, 240, 240, 480, 480);
            assert(dmg.count == 2);
            /* L-shaped overlap (hub-like corner overlap with huge union bloat) stays separate */
            lume_damage_reset(&dmg);
            lume_damage_add(&dmg, 100, 200, 230, 224, 480, 480); /* horizontal needle */
            lume_damage_add(&dmg, 206, 100, 230, 224, 480, 480); /* vertical needle sharing 24x24 hub */
            assert(dmg.count == 2);
            /* 8-slot overflow degrades cleanly to 1 enclosing bounding box */
            lume_damage_reset(&dmg);
            for (int k = 0; k < LUME_DAMAGE_MAX_RECTS; k++) {
                lume_damage_add(&dmg, k * 40, k * 40, k * 40 + 10, k * 40 + 10, 480, 480);
            }
            assert(dmg.count == LUME_DAMAGE_MAX_RECTS);
            lume_damage_add(&dmg, 400, 400, 420, 420, 480, 480);
            assert(dmg.count == 1);
            assert(dmg.rects[0].x0 == 0 && dmg.rects[0].y0 == 0 &&
                   dmg.rects[0].x1 == 420 && dmg.rects[0].y1 == 420);
            /* 2-pixel alignment (CO5300 invariant) */
            lume_damage_reset(&dmg);
            lume_damage_add(&dmg, 11, 13, 21, 23, 480, 480);
            lume_damage_add(&dmg, 101, 103, 121, 131, 480, 480);
            lume_damage_align2(&dmg, 480, 480);
            assert(dmg.count == 2);
            for (int k = 0; k < dmg.count; k++) {
                assert((dmg.rects[k].x0 & 1) == 0 && (dmg.rects[k].y0 & 1) == 0);
                assert((dmg.rects[k].x1 & 1) == 0 && (dmg.rects[k].y1 & 1) == 0);
            }
            assert(lume_damage_intersects(&dmg, 10, 12, 12, 14) == 1);
            assert(lume_damage_intersects(&dmg, 50, 50, 60, 60) == 0);
            lume_render_dirty_t b = lume_damage_bounds(&dmg);
            assert(b.valid && b.x0 == 10 && b.y0 == 12 && b.x1 == 122 && b.y1 == 132);
            puts("PASS lume_damage_t merge/L-nonmerge/overflow-degrade/align2/intersects");
        }

        /* K6 r289 speedometer worst-case reproduction: simultaneous update of
         * needle (prev + curr) + speed readout Text (144..336, 244..308) +
         * trip readout Text (204..384, 364..388). Must keep disjoint damage
         * rects, cull ALL 3 x 320px Arcs (inner-hole + tight-sweep bbox), and
         * produce bit-identical pixels to full-frame execution. */
        {
            lume_draw_cmd_t arcs_only[3] = {
                {.kind=LUME_DRAW_ARC, .x=240, .y=242, .w=158, .h=5, .from_deg=135, .to_deg=260, .color=0x3693},
                {.kind=LUME_DRAW_ARC, .x=240, .y=242, .w=158, .h=5, .from_deg=260, .to_deg=343, .color=0xFD80},
                {.kind=LUME_DRAW_ARC, .x=240, .y=242, .w=158, .h=5, .from_deg=343, .to_deg=45,  .color=0xFB4F},
            };
            lume_draw_list_t al;
            lume_render_init(&al, arcs_only, 3);
            al.count = 3;

            lume_damage_t sp_dmg;
            lume_damage_reset(&sp_dmg);
            lume_damage_add(&sp_dmg, 148, 126, 252, 254, 480, 480); /* needle prev (r<132) */
            lume_damage_add(&sp_dmg, 228, 114, 260, 254, 480, 480); /* needle curr (r<132) */
            lume_damage_add(&sp_dmg, 144, 244, 336, 308, 480, 480); /* speedShown Text */
            lume_damage_add(&sp_dmg, 204, 364, 384, 388, 480, 480); /* tripKm Text */
            lume_damage_align2(&sp_dmg, 480, 480);
            assert(sp_dmg.count >= 2 && sp_dmg.count <= 4);

            /* Verify ALL 3 Arcs are completely culled across all damage rects! */
            lume_render_execute_damage(&al, fb_dirty, 480, 480, 480, &sp_dmg);
            assert(!al.dirty.valid && al.damage.count == 0);

            /* Verify bit-exactness of full speedometer scene with multi-rect damage */
            lume_render_execute(&dlist, fb_full, 480, 480, 480);
            memcpy(fb_dirty, fb_full, sizeof(fb_full));
            for (int k = 0; k < sp_dmg.count; k++) {
                lume_render_dirty_t r = sp_dmg.rects[k];
                for (int32_t y = r.y0; y < r.y1; y++)
                    lume_raster_fill_span(fb_dirty + (size_t)y * 480, r.x0, r.x1, 0x0000);
            }
            lume_render_execute_damage(&dlist, fb_dirty, 480, 480, 480, &sp_dmg);
            assert(memcmp(fb_dirty, fb_full, sizeof(fb_full)) == 0);

            /* Compare single-bbox union (r288) vs multi-rect damage (r289) */
            lume_render_dirty_t single_bbox = lume_damage_bounds(&sp_dmg);
            clock_t tb0 = clock();
            for (int n = 0; n < 200; n++)
                lume_render_execute_clipped(&dlist, fb_dirty, 480, 480, 480, &single_bbox);
            double single_ms = 1000.0 * (clock() - tb0) / CLOCKS_PER_SEC / 200.0;
            clock_t tb1 = clock();
            for (int n = 0; n < 200; n++)
                lume_render_execute_damage(&dlist, fb_dirty, 480, 480, 480, &sp_dmg);
            double multi_ms = 1000.0 * (clock() - tb1) / CLOCKS_PER_SEC / 200.0;
            printf("PASS speedometer multi-rect (%d rects, 0/3 arcs rasterized): single-bbox=%.4f ms vs multi-rect=%.4f ms (%.1fx faster)\n",
                   sp_dmg.count, single_ms, multi_ms, multi_ms > 0 ? single_ms / multi_ms : 0.0);
        }

        /* r299: SRAM line-stripe ring bit-exactness via lume_render_execute_clipped_to().
         * Rasterise the full 480x480 scene into a 4-row SRAM-sized stripe buffer
         * (4 * 480 = 1920 px = 3840 B), copy each stripe sequentially back to a
         * destination frame, and assert 100.0000% pixel identity vs full-frame
         * lume_render_execute() across both full-width and partial sub-rect clips. */
        {
            static uint16_t sram_stripe[4 * 480];
            static uint16_t fb_stripe[480 * 480];
            lume_render_execute(&dlist, fb_full, 480, 480, 480);
            memset(fb_stripe, 0x5A, sizeof(fb_stripe));

            /* Full-width 4-row stripes */
            for (int32_t y = 0; y < 480; y += 4) {
                int32_t y1 = y + 4 <= 480 ? y + 4 : 480;
                lume_render_dirty_t clip = {0, y, 480, y1, 1};
                if (!lume_render_list_covers_opaque(&dlist, &clip)) {
                    lume_raster_fill_span(sram_stripe, 0, (y1 - y) * 480, 0x0000);
                }
                lume_render_execute_clipped_to(&dlist, sram_stripe, 480, 480, 480, &clip);
                memcpy(fb_stripe + (size_t)y * 480, sram_stripe,
                       (size_t)(y1 - y) * 480 * sizeof(uint16_t));
            }
            assert(memcmp(fb_stripe, fb_full, sizeof(fb_full)) == 0);

            /* Partial-width sub-rect stripes (odd/non-zero x0, narrow stride) */
            lume_render_dirty_t sub_rect = {64, 50, 340, 390, 1};
            int32_t rw = sub_rect.x1 - sub_rect.x0;
            int32_t srows = (4 * 480) / rw;
            assert(srows >= 4);
            for (int32_t y = sub_rect.y0; y < sub_rect.y1; y++) {
                lume_raster_fill_span(fb_stripe + (size_t)y * 480, sub_rect.x0, sub_rect.x1, 0xBEEF);
            }
            for (int32_t y = sub_rect.y0; y < sub_rect.y1; y += srows) {
                int32_t y1 = y + srows <= sub_rect.y1 ? y + srows : sub_rect.y1;
                int32_t rh = y1 - y;
                lume_render_dirty_t clip = {sub_rect.x0, y, sub_rect.x1, y1, 1};
                if (!lume_render_list_covers_opaque(&dlist, &clip)) {
                    lume_raster_fill_span(sram_stripe, 0, rh * rw, 0x0000);
                }
                lume_render_execute_clipped_to(&dlist, sram_stripe, 480, 480, (uint32_t)rw, &clip);
                for (int32_t r = 0; r < rh; r++) {
                    memcpy(fb_stripe + (size_t)(y + r) * 480 + sub_rect.x0,
                           sram_stripe + (size_t)r * rw,
                           (size_t)rw * sizeof(uint16_t));
                }
            }
            assert(memcmp(fb_stripe, fb_full, sizeof(fb_full)) == 0);
            puts("PASS r299 SRAM stripe lume_render_execute_clipped_to (full + sub-rect bit-exact)");
        }
    }

    /* r306: per-command scissor clipping (has_clip) across all 5 draw kinds,
     * opaque-cover rejection, empty-clip skip, and tiled/striped bit-identity. */
    {
        static uint16_t img[32 * 24];
        static uint8_t img_a[32 * 24];
        for (int i = 0; i < 32 * 24; i++) {
            img[i] = (uint16_t)(0x2104u + (i * 29u));
            img_a[i] = (uint8_t)((i * 13u) & 0xFFu);
        }
        lume_draw_cmd_t ccmds[8];
        lume_draw_list_t clist;
        lume_render_init(&clist, ccmds, 8);
        /* Unclipped background */
        assert(lume_render_push(&clist, (lume_draw_cmd_t){
            .kind=LUME_DRAW_RECT, .x=0, .y=0, .w=W, .h=H, .color=0x0841}) == 0);
        /* Clipped opaque rect: covers full WxH geometrically, clipped to [10,50)x[12,48) */
        assert(lume_render_push(&clist, (lume_draw_cmd_t){
            .kind=LUME_DRAW_RECT, .x=0, .y=0, .w=W, .h=H, .color=0xF800,
            .clip_x0=10, .clip_y0=12, .clip_x1=50, .clip_y1=48, .has_clip=1}) == 0);
        /* Clipped rounded rect overflowing left and top of clip */
        assert(lume_render_push(&clist, (lume_draw_cmd_t){
            .kind=LUME_DRAW_ROUNDED_RECT, .x=4, .y=6, .w=52, .h=46, .radius=8, .color=0x07E0,
            .clip_x0=14, .clip_y0=16, .clip_x1=46, .clip_y1=44, .has_clip=1}) == 0);
        /* Clipped opaque image */
        assert(lume_render_push(&clist, (lume_draw_cmd_t){
            .kind=LUME_DRAW_IMAGE, .x=8, .y=14, .w=32, .h=24, .pixels=img, .src_w=32, .src_h=24,
            .clip_x0=16, .clip_y0=18, .clip_x1=34, .clip_y1=34, .has_clip=1}) == 0);
        /* Clipped A8 image */
        assert(lume_render_push(&clist, (lume_draw_cmd_t){
            .kind=LUME_DRAW_IMAGE, .x=22, .y=18, .w=32, .h=24, .pixels=img, .src_w=32, .src_h=24,
            .alpha_pixels=img_a,
            .clip_x0=28, .clip_y0=20, .clip_x1=44, .clip_y1=40, .has_clip=1}) == 0);
        /* Clipped arc */
        assert(lume_render_push(&clist, (lume_draw_cmd_t){
            .kind=LUME_DRAW_ARC, .x=32, .y=32, .w=24, .h=5, .from_deg=0, .to_deg=360, .color=0x001F,
            .clip_x0=14, .clip_y0=16, .clip_x1=46, .clip_y1=44, .has_clip=1}) == 0);
        /* Clipped text overflowing clip on both X and Y */
        assert(lume_render_push(&clist, (lume_draw_cmd_t){
            .kind=LUME_DRAW_TEXT, .x=6, .y=22, .w=52, .h=20, .color=0xFFFF,
            .utf8="CLIPPED", .font=&lume_font_14, .text_mode=LUME_TEXT_CLIP,
            .text_align=LUME_TEXT_CENTER,
            .clip_x0=18, .clip_y0=24, .clip_x1=42, .clip_y1=36, .has_clip=1}) == 0);

        /* Opaque cover must NOT count a clipped rect outside its clip bounds */
        lume_draw_cmd_t only_clipped[1] = { ccmds[1] };
        lume_draw_list_t olist;
        lume_render_init(&olist, only_clipped, 1);
        olist.count = 1;
        lume_render_dirty_t q_wide = {0, 0, W, H, 1};
        lume_render_dirty_t q_inside = {12, 14, 48, 46, 1};
        assert(lume_render_list_covers_opaque(&olist, &q_wide) == 0);
        assert(lume_render_list_covers_opaque(&olist, &q_inside) == 1);

        /* Full-frame render: zero bleed outside [10,50)x[12,48) over bg 0x0841 */
        for (int i = 0; i < S * H; i++) ref[i] = got[i] = 0x5A5A;
        lume_render_execute(&clist, ref, W, H, S);
        for (int y = 0; y < H; y++) {
            for (int x = 0; x < W; x++) {
                if (x < 10 || x >= 50 || y < 12 || y >= 48) {
                    assert(ref[(size_t)y * S + x] == 0x0841);
                }
            }
        }
        /* Disjoint 16x16 tiled render must be bit-identical to full-frame */
        for (int ty = 0; ty < H; ty += 16) {
            for (int tx = 0; tx < W; tx += 16) {
                lume_render_dirty_t tile = {tx, ty, tx + 16, ty + 16, 1};
                lume_render_execute_clipped(&clist, got, W, H, S, &tile);
            }
        }
        assert(memcmp(got, ref, sizeof(got)) == 0);

        /* 4-row SRAM stripe execute_clipped_to must also be bit-identical */
        uint16_t stripe[4 * W];
        for (int i = 0; i < S * H; i++) got[i] = 0x5A5A;
        for (int y = 0; y < H; y += 4) {
            lume_render_dirty_t clip = {0, y, W, y + 4, 1};
            lume_render_execute_clipped_to(&clist, stripe, W, H, W, &clip);
            for (int r = 0; r < 4; r++) {
                memcpy(got + (size_t)(y + r) * S, stripe + (size_t)r * W, W * sizeof(uint16_t));
            }
        }
        assert(memcmp(got, ref, sizeof(got)) == 0);

        /* Empty/disjoint per-command clip must skip drawing and leave dirty invalid */
        lume_draw_cmd_t empty_cmd[1] = {{
            .kind=LUME_DRAW_RECT, .x=0, .y=0, .w=W, .h=H, .color=0xFFFF,
            .clip_x0=20, .clip_y0=20, .clip_x1=20, .clip_y1=30, .has_clip=1
        }};
        lume_draw_list_t elist;
        lume_render_init(&elist, empty_cmd, 1);
        elist.count = 1;
        lume_render_execute(&elist, got, W, H, S);
        assert(!elist.dirty.valid);
        assert(memcmp(got, ref, sizeof(got)) == 0);
        puts("PASS r306 per-command scissor clip (all 5 kinds, opaque-cover, tiled+stripe bit-exact)");
    }
    return 0;
}
