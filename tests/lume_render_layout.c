/* Freestanding K3 layout solver harness (zero LVGL dependency):
 * cc -std=c11 -O2 -Wall -Wextra -Werror
 *   -I firmware/components/lume-render/include
 *   -I firmware/components/lume-ui-bridge/include
 *   tests/lume_render_layout.c
 *   firmware/components/lume-render/{lume_render,lume_render_text,lume_render_font,lume_render_fonts,lume_render_layout}.c
 *   -o /tmp/lume_render_layout && /tmp/lume_render_layout
 *
 * Expected rects for fixtures 1..28 were empirically measured against vendored
 * LVGL 9.x (firmware/components/lvgl/) using exact lume_ui_bridge.c mappings
 * and archived in artifacts/r283-wt/lvgl-oracle-28fixtures.txt (TOTAL_DIFFS=0).
 */
#include "lume_render_layout.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static int g_pass = 0;

static lume_layout_node_t make_box(int32_t w, int32_t h)
{
    lume_layout_node_t n;
    lume_layout_node_init(&n);
    n.kind = LUME_LAYOUT_NODE_VIEW;
    n.w_mode = LUME_SIZE_PX; n.w_val = w;
    n.h_mode = LUME_SIZE_PX; n.h_val = h;
    return n;
}

static void check_rects(const char *name, lume_layout_tree_t *t,
                        const lume_layout_rect_t *exp, size_t n)
{
    lume_layout_stats_t st;
    int rc = lume_render_layout(t, &st);
    assert(rc == 0 && st.error == 0 && st.converged == 1);
    assert(t->count == n);
    for (size_t i = 0; i < n; i++) {
        lume_layout_rect_t g = t->rects[i];
        if (g.x != exp[i].x || g.y != exp[i].y || g.w != exp[i].w || g.h != exp[i].h) {
            fprintf(stderr, "FAIL %s node[%zu]: got=(%d,%d,%d,%d) exp=(%d,%d,%d,%d)\n",
                    name, i, g.x, g.y, g.w, g.h, exp[i].x, exp[i].y, exp[i].w, exp[i].h);
            assert(0);
        }
    }
    printf("PASS %-28s (%zu nodes, %d iters)\n", name, n, st.iterations);
    g_pass++;
}

int main(void)
{
    lume_layout_node_t nodes[136];
    lume_layout_rect_t rects[136];
    lume_layout_work_t work[136];
    lume_layout_tree_t t;

    /* 1. row_start: padding + gap + start/start */
    lume_layout_tree_init(&t, nodes, rects, work, 136);
    {
        lume_layout_node_t r = make_box(300, 100);
        r.display = LUME_DISPLAY_FLEX; r.flex_flow = LUME_LAYOUT_FLOW_ROW;
        r.pad_left = 10; r.pad_top = 8; r.pad_right = 10; r.pad_bottom = 8;
        r.col_gap = 12; r.row_gap = 12;
        int32_t ri = lume_layout_tree_add(&t, LUME_LAYOUT_NONE, &r);
        lume_layout_node_t a = make_box(50, 30), b = make_box(70, 40), c = make_box(40, 20);
        lume_layout_tree_add(&t, ri, &a);
        lume_layout_tree_add(&t, ri, &b);
        lume_layout_tree_add(&t, ri, &c);
        const lume_layout_rect_t exp[] = {
            {0, 0, 300, 100}, {10, 8, 50, 30}, {72, 8, 70, 40}, {154, 8, 40, 20}
        };
        check_rects("row_start", &t, exp, 4);
    }

    /* 2. row_center_odd: verifies LVGL ((track_cross+1)&~1) odd cross rounding */
    lume_layout_tree_init(&t, nodes, rects, work, 136);
    {
        lume_layout_node_t r = make_box(300, 101);
        r.display = LUME_DISPLAY_FLEX; r.flex_flow = LUME_LAYOUT_FLOW_ROW;
        r.justify_content = LUME_LAYOUT_ALIGN_CENTER;
        r.align_items = LUME_LAYOUT_CROSS_CENTER;
        r.col_gap = 10; r.row_gap = 10;
        int32_t ri = lume_layout_tree_add(&t, LUME_LAYOUT_NONE, &r);
        lume_layout_node_t a = make_box(60, 31), b = make_box(80, 51);
        lume_layout_tree_add(&t, ri, &a);
        lume_layout_tree_add(&t, ri, &b);
        const lume_layout_rect_t exp[] = {
            {0, 0, 300, 101}, {75, 35, 60, 31}, {145, 25, 80, 51}
        };
        check_rects("row_center_odd", &t, exp, 3);
    }

    /* 3. row_end_margin: justify=end, align=end, asymmetric margins */
    lume_layout_tree_init(&t, nodes, rects, work, 136);
    {
        lume_layout_node_t r = make_box(300, 100);
        r.display = LUME_DISPLAY_FLEX; r.flex_flow = LUME_LAYOUT_FLOW_ROW;
        r.justify_content = LUME_LAYOUT_ALIGN_END;
        r.align_items = LUME_LAYOUT_CROSS_END;
        r.pad_right = 10; r.pad_bottom = 6; r.col_gap = 8;
        int32_t ri = lume_layout_tree_add(&t, LUME_LAYOUT_NONE, &r);
        lume_layout_node_t a = make_box(40, 30), b = make_box(50, 50);
        a.margin_left = 4; a.margin_right = 6; a.margin_bottom = 5;
        b.margin_bottom = 3;
        lume_layout_tree_add(&t, ri, &a);
        lume_layout_tree_add(&t, ri, &b);
        const lume_layout_rect_t exp[] = {
            {0, 0, 300, 100}, {186, 59, 40, 30}, {240, 41, 50, 50}
        };
        check_rects("row_end_margin", &t, exp, 3);
    }

    /* 4. row_space_between */
    lume_layout_tree_init(&t, nodes, rects, work, 136);
    {
        lume_layout_node_t r = make_box(320, 80);
        r.display = LUME_DISPLAY_FLEX; r.flex_flow = LUME_LAYOUT_FLOW_ROW;
        r.justify_content = LUME_LAYOUT_ALIGN_SPACE_BETWEEN;
        r.align_items = LUME_LAYOUT_CROSS_CENTER;
        r.pad_left = 10; r.pad_right = 10;
        int32_t ri = lume_layout_tree_add(&t, LUME_LAYOUT_NONE, &r);
        lume_layout_node_t a = make_box(40, 20), b = make_box(60, 40), c = make_box(50, 30);
        lume_layout_tree_add(&t, ri, &a);
        lume_layout_tree_add(&t, ri, &b);
        lume_layout_tree_add(&t, ri, &c);
        const lume_layout_rect_t exp[] = {
            {0, 0, 320, 80}, {10, 30, 40, 20}, {125, 20, 60, 40}, {260, 25, 50, 30}
        };
        check_rects("row_space_between", &t, exp, 4);
    }

    /* 5. row_space_around */
    lume_layout_tree_init(&t, nodes, rects, work, 136);
    {
        lume_layout_node_t r = make_box(300, 80);
        r.display = LUME_DISPLAY_FLEX; r.flex_flow = LUME_LAYOUT_FLOW_ROW;
        r.justify_content = LUME_LAYOUT_ALIGN_SPACE_AROUND;
        r.align_items = LUME_LAYOUT_CROSS_CENTER;
        int32_t ri = lume_layout_tree_add(&t, LUME_LAYOUT_NONE, &r);
        lume_layout_node_t a = make_box(40, 20), b = make_box(40, 20), c = make_box(40, 20);
        lume_layout_tree_add(&t, ri, &a);
        lume_layout_tree_add(&t, ri, &b);
        lume_layout_tree_add(&t, ri, &c);
        const lume_layout_rect_t exp[] = {
            {0, 0, 300, 80}, {30, 30, 40, 20}, {130, 30, 40, 20}, {230, 30, 40, 20}
        };
        check_rects("row_space_around", &t, exp, 4);
    }

    /* 6. row_space_evenly */
    lume_layout_tree_init(&t, nodes, rects, work, 136);
    {
        lume_layout_node_t r = make_box(300, 80);
        r.display = LUME_DISPLAY_FLEX; r.flex_flow = LUME_LAYOUT_FLOW_ROW;
        r.justify_content = LUME_LAYOUT_ALIGN_SPACE_EVENLY;
        r.align_items = LUME_LAYOUT_CROSS_CENTER;
        int32_t ri = lume_layout_tree_add(&t, LUME_LAYOUT_NONE, &r);
        lume_layout_node_t a = make_box(40, 20), b = make_box(60, 20);
        lume_layout_tree_add(&t, ri, &a);
        lume_layout_tree_add(&t, ri, &b);
        const lume_layout_rect_t exp[] = {
            {0, 0, 300, 80}, {66, 30, 40, 20}, {172, 30, 60, 20}
        };
        check_rects("row_space_evenly", &t, exp, 3);
    }

    /* 7. column_center_border: padding + border_width inset */
    lume_layout_tree_init(&t, nodes, rects, work, 136);
    {
        lume_layout_node_t r = make_box(200, 240);
        r.display = LUME_DISPLAY_FLEX; r.flex_flow = LUME_LAYOUT_FLOW_COLUMN;
        r.justify_content = LUME_LAYOUT_ALIGN_CENTER;
        r.align_items = LUME_LAYOUT_CROSS_CENTER;
        r.pad_top = 10; r.pad_bottom = 10; r.pad_left = 12; r.pad_right = 12;
        r.border_width = 2; r.row_gap = 14; r.col_gap = 14;
        int32_t ri = lume_layout_tree_add(&t, LUME_LAYOUT_NONE, &r);
        lume_layout_node_t a = make_box(80, 30), b = make_box(120, 40);
        lume_layout_tree_add(&t, ri, &a);
        lume_layout_tree_add(&t, ri, &b);
        const lume_layout_rect_t exp[] = {
            {0, 0, 200, 240}, {60, 78, 80, 30}, {40, 122, 120, 40}
        };
        check_rects("column_center_border", &t, exp, 3);
    }

    /* 8. column_stretch: default width stretches to 100%, explicit preserved */
    lume_layout_tree_init(&t, nodes, rects, work, 136);
    {
        lume_layout_node_t r = make_box(240, 200);
        r.display = LUME_DISPLAY_FLEX; r.flex_flow = LUME_LAYOUT_FLOW_COLUMN;
        r.align_items = LUME_LAYOUT_CROSS_STRETCH;
        r.pad_left = 10; r.pad_right = 10; r.row_gap = 8;
        int32_t ri = lume_layout_tree_add(&t, LUME_LAYOUT_NONE, &r);
        lume_layout_node_t a; lume_layout_node_init(&a);
        a.h_mode = LUME_SIZE_PX; a.h_val = 40;
        lume_layout_node_t b = make_box(90, 40);
        lume_layout_tree_add(&t, ri, &a);
        lume_layout_tree_add(&t, ri, &b);
        const lume_layout_rect_t exp[] = {
            {0, 0, 240, 200}, {10, 0, 220, 40}, {10, 48, 90, 40}
        };
        check_rects("column_stretch", &t, exp, 3);
    }

    /* 9. grow_proportional_rem: 220px split 1:1:1 -> 73, 73, 74 (LVGL remainder) */
    lume_layout_tree_init(&t, nodes, rects, work, 136);
    {
        lume_layout_node_t r = make_box(320, 60);
        r.display = LUME_DISPLAY_FLEX; r.flex_flow = LUME_LAYOUT_FLOW_ROW;
        r.align_items = LUME_LAYOUT_CROSS_CENTER;
        r.pad_left = 10; r.pad_right = 10; r.col_gap = 10;
        int32_t ri = lume_layout_tree_add(&t, LUME_LAYOUT_NONE, &r);
        lume_layout_node_t f = make_box(50, 30);
        lume_layout_node_t g1 = make_box(0, 30); g1.flex_grow = 1;
        lume_layout_node_t g2 = make_box(0, 30); g2.flex_grow = 1;
        lume_layout_node_t g3 = make_box(0, 30); g3.flex_grow = 1;
        lume_layout_tree_add(&t, ri, &f);
        lume_layout_tree_add(&t, ri, &g1);
        lume_layout_tree_add(&t, ri, &g2);
        lume_layout_tree_add(&t, ri, &g3);
        const lume_layout_rect_t exp[] = {
            {0, 0, 320, 60}, {10, 15, 50, 30},
            {70, 15, 73, 30}, {153, 15, 73, 30}, {236, 15, 74, 30}
        };
        check_rects("grow_proportional_rem", &t, exp, 5);
    }

    /* 10. grow_min_max_clamp: iterative min/max clamping & redistribution */
    lume_layout_tree_init(&t, nodes, rects, work, 136);
    {
        lume_layout_node_t r = make_box(300, 60);
        r.display = LUME_DISPLAY_FLEX; r.flex_flow = LUME_LAYOUT_FLOW_ROW;
        r.col_gap = 10;
        int32_t ri = lume_layout_tree_add(&t, LUME_LAYOUT_NONE, &r);
        lume_layout_node_t g1 = make_box(0, 30); g1.flex_grow = 1; g1.max_w = 50; g1.flags |= LUME_LAYOUT_F_HAS_MAX_W;
        lume_layout_node_t g2 = make_box(0, 30); g2.flex_grow = 1;
        lume_layout_node_t g3 = make_box(0, 30); g3.flex_grow = 2; g3.min_w = 180;
        lume_layout_tree_add(&t, ri, &g1);
        lume_layout_tree_add(&t, ri, &g2);
        lume_layout_tree_add(&t, ri, &g3);
        const lume_layout_rect_t exp[] = {
            {0, 0, 300, 60}, {0, 0, 50, 30}, {60, 0, 50, 30}, {120, 0, 180, 30}
        };
        check_rects("grow_min_max_clamp", &t, exp, 4);
    }

    /* 11. percent_with_margin: LVGL subtracts own margins from pct size */
    lume_layout_tree_init(&t, nodes, rects, work, 136);
    {
        lume_layout_node_t r = make_box(400, 200);
        r.display = LUME_DISPLAY_FLEX; r.flex_flow = LUME_LAYOUT_FLOW_ROW;
        r.pad_left = 20; r.pad_right = 20; r.pad_top = 10; r.pad_bottom = 10;
        int32_t ri = lume_layout_tree_add(&t, LUME_LAYOUT_NONE, &r);
        lume_layout_node_t a; lume_layout_node_init(&a);
        a.w_mode = LUME_SIZE_PCT; a.w_val = LUME_LAYOUT_PCT(50);
        a.h_mode = LUME_SIZE_PCT; a.h_val = LUME_LAYOUT_PCT(100);
        a.margin_left = 5; a.margin_right = 5;
        lume_layout_node_t b; lume_layout_node_init(&b);
        b.w_mode = LUME_SIZE_PCT; b.w_val = LUME_LAYOUT_PCT(25);
        b.h_mode = LUME_SIZE_PCT; b.h_val = LUME_LAYOUT_PCT(50);
        lume_layout_tree_add(&t, ri, &a);
        lume_layout_tree_add(&t, ri, &b);
        const lume_layout_rect_t exp[] = {
            {0, 0, 400, 200}, {25, 10, 170, 180}, {200, 10, 90, 90}
        };
        check_rects("percent_with_margin", &t, exp, 3);
    }

    /* 12. wrap_row_tracks: 3 wrapped tracks with centered cross/track alignment */
    lume_layout_tree_init(&t, nodes, rects, work, 136);
    {
        lume_layout_node_t r = make_box(220, 200);
        r.display = LUME_DISPLAY_FLEX; r.flex_flow = LUME_LAYOUT_FLOW_ROW_WRAP;
        r.justify_content = LUME_LAYOUT_ALIGN_CENTER;
        r.align_items = LUME_LAYOUT_CROSS_CENTER;
        r.pad_left = 10; r.pad_right = 10; r.pad_top = 10; r.pad_bottom = 10;
        r.col_gap = 10; r.row_gap = 12;
        int32_t ri = lume_layout_tree_add(&t, LUME_LAYOUT_NONE, &r);
        int ws[5] = {80, 90, 80, 80, 100}, hs[5] = {30, 40, 25, 35, 20};
        for (int i = 0; i < 5; i++) {
            lume_layout_node_t c = make_box(ws[i], hs[i]);
            lume_layout_tree_add(&t, ri, &c);
        }
        const lume_layout_rect_t exp[] = {
            {0, 0, 220, 200},
            {20, 45, 80, 30}, {110, 40, 90, 40},
            {25, 97, 80, 25}, {115, 92, 80, 35},
            {60, 139, 100, 20}
        };
        check_rects("wrap_row_tracks", &t, exp, 6);
    }

    /* 13. wrap_column_tracks */
    lume_layout_tree_init(&t, nodes, rects, work, 136);
    {
        lume_layout_node_t r = make_box(240, 130);
        r.display = LUME_DISPLAY_FLEX; r.flex_flow = LUME_LAYOUT_FLOW_COLUMN_WRAP;
        r.pad_top = 10; r.pad_bottom = 10; r.pad_left = 10; r.pad_right = 10;
        r.row_gap = 8; r.col_gap = 12;
        int32_t ri = lume_layout_tree_add(&t, LUME_LAYOUT_NONE, &r);
        int ws[4] = {60, 80, 50, 70}, hs[4] = {50, 50, 60, 40};
        for (int i = 0; i < 4; i++) {
            lume_layout_node_t c = make_box(ws[i], hs[i]);
            lume_layout_tree_add(&t, ri, &c);
        }
        const lume_layout_rect_t exp[] = {
            {0, 0, 240, 130},
            {10, 10, 60, 50}, {10, 68, 80, 50},
            {102, 10, 50, 60}, {102, 78, 70, 40}
        };
        check_rects("wrap_column_tracks", &t, exp, 5);
    }

    /* 14. wrap_oversized_item: guarantees >= 1 item per track */
    lume_layout_tree_init(&t, nodes, rects, work, 136);
    {
        lume_layout_node_t r = make_box(100, 160);
        r.display = LUME_DISPLAY_FLEX; r.flex_flow = LUME_LAYOUT_FLOW_ROW_WRAP;
        r.col_gap = 8; r.row_gap = 10;
        int32_t ri = lume_layout_tree_add(&t, LUME_LAYOUT_NONE, &r);
        lume_layout_node_t a = make_box(140, 30), b = make_box(50, 25);
        lume_layout_tree_add(&t, ri, &a);
        lume_layout_tree_add(&t, ri, &b);
        const lume_layout_rect_t exp[] = {
            {0, 0, 100, 160}, {0, 0, 140, 30}, {0, 40, 50, 25}
        };
        check_rects("wrap_oversized_item", &t, exp, 3);
    }

    /* 15. absolute_and_anchor: IGNORE_LAYOUT + translate% + OUT_BOTTOM_MID */
    lume_layout_tree_init(&t, nodes, rects, work, 136);
    {
        lume_layout_node_t r = make_box(300, 200);
        r.display = LUME_DISPLAY_FLEX; r.flex_flow = LUME_LAYOUT_FLOW_ROW;
        r.justify_content = LUME_LAYOUT_ALIGN_CENTER;
        r.align_items = LUME_LAYOUT_CROSS_CENTER;
        r.pad_left = 10; r.pad_top = 10; r.pad_right = 10; r.pad_bottom = 10;
        int32_t ri = lume_layout_tree_add(&t, LUME_LAYOUT_NONE, &r);
        lume_layout_node_t a = make_box(80, 40);
        int32_t ai = lume_layout_tree_add(&t, ri, &a);
        lume_layout_node_t abs1 = make_box(40, 20);
        abs1.flags |= LUME_LAYOUT_F_IGNORE_LAYOUT | LUME_LAYOUT_F_HAS_ALIGN | LUME_LAYOUT_F_TR_X_PCT;
        abs1.align = LUME_ANCHOR_BOTTOM_RIGHT;
        abs1.align_ofs_x = -4; abs1.align_ofs_y = -6;
        abs1.translate_x = LUME_LAYOUT_PCT(-50);
        lume_layout_tree_add(&t, ri, &abs1);
        lume_layout_node_t anc = make_box(50, 16);
        anc.flags |= LUME_LAYOUT_F_IGNORE_LAYOUT | LUME_LAYOUT_F_HAS_ALIGN;
        anc.align = LUME_ANCHOR_OUT_BOTTOM_MID;
        anc.align_target = ai; anc.align_ofs_y = 6;
        lume_layout_tree_add(&t, ri, &anc);
        const lume_layout_rect_t exp[] = {
            {0, 0, 300, 200}, {110, 80, 80, 40}, {226, 164, 40, 20}, {125, 126, 50, 16}
        };
        check_rects("absolute_and_anchor", &t, exp, 4);
    }

    /* 16. text_intrinsic_content: K2 font metrics inside auto-sized column */
    lume_layout_tree_init(&t, nodes, rects, work, 136);
    {
        lume_layout_node_t root = make_box(480, 480);
        int32_t ri = lume_layout_tree_add(&t, LUME_LAYOUT_NONE, &root);
        lume_layout_node_t card; lume_layout_node_init(&card);
        card.w_mode = LUME_SIZE_CONTENT; card.h_mode = LUME_SIZE_CONTENT;
        card.display = LUME_DISPLAY_FLEX; card.flex_flow = LUME_LAYOUT_FLOW_COLUMN;
        card.pad_left = 12; card.pad_right = 12; card.pad_top = 8; card.pad_bottom = 8;
        card.row_gap = 6; card.x = 20; card.y = 30;
        int32_t ci = lume_layout_tree_add(&t, ri, &card);
        lume_layout_node_t t1; lume_layout_node_init(&t1);
        t1.kind = LUME_LAYOUT_NODE_TEXT; t1.utf8 = "AV"; t1.font = &lume_font_14;
        lume_layout_node_t t2; lume_layout_node_init(&t2);
        t2.kind = LUME_LAYOUT_NODE_TEXT; t2.utf8 = "Hello"; t2.font = &lume_font_20;
        lume_layout_tree_add(&t, ci, &t1);
        lume_layout_tree_add(&t, ci, &t2);
        const lume_layout_rect_t exp[] = {
            {0, 0, 480, 480}, {20, 30, 77, 60}, {32, 38, 20, 16}, {32, 60, 53, 22}
        };
        check_rects("text_intrinsic_content", &t, exp, 4);
    }

    /* 17. percent_content_cycle: bounded termination + LVGL cycle break */
    lume_layout_tree_init(&t, nodes, rects, work, 136);
    {
        lume_layout_node_t root = make_box(480, 480);
        int32_t ri = lume_layout_tree_add(&t, LUME_LAYOUT_NONE, &root);
        lume_layout_node_t cont; lume_layout_node_init(&cont);
        cont.w_mode = LUME_SIZE_CONTENT; cont.h_mode = LUME_SIZE_CONTENT;
        cont.display = LUME_DISPLAY_FLEX; cont.flex_flow = LUME_LAYOUT_FLOW_ROW;
        cont.pad_left = 10; cont.pad_right = 10; cont.pad_top = 8; cont.pad_bottom = 8;
        int32_t ci = lume_layout_tree_add(&t, ri, &cont);
        lume_layout_node_t pct; lume_layout_node_init(&pct);
        pct.w_mode = LUME_SIZE_PCT; pct.w_val = LUME_LAYOUT_PCT(50);
        pct.h_mode = LUME_SIZE_PCT; pct.h_val = LUME_LAYOUT_PCT(50);
        pct.pad_left = 4; pct.pad_right = 4; pct.pad_top = 3; pct.pad_bottom = 3;
        lume_layout_tree_add(&t, ci, &pct);
        const lume_layout_rect_t exp[] = {
            {0, 0, 480, 480}, {0, 0, 28, 22}, {10, 8, 8, 6}
        };
        check_rects("percent_content_cycle", &t, exp, 3);
    }

    /* 18. container_overflow_small: fixed items exceed container + grow min clamp */
    lume_layout_tree_init(&t, nodes, rects, work, 136);
    {
        lume_layout_node_t r = make_box(100, 60);
        r.display = LUME_DISPLAY_FLEX; r.flex_flow = LUME_LAYOUT_FLOW_ROW;
        r.col_gap = 10;
        int32_t ri = lume_layout_tree_add(&t, LUME_LAYOUT_NONE, &r);
        lume_layout_node_t a = make_box(80, 30), b = make_box(70, 30);
        lume_layout_node_t g = make_box(0, 30); g.flex_grow = 1; g.min_w = 12;
        lume_layout_tree_add(&t, ri, &a);
        lume_layout_tree_add(&t, ri, &b);
        lume_layout_tree_add(&t, ri, &g);
        const lume_layout_rect_t exp[] = {
            {0, 0, 100, 60}, {0, 0, 80, 30}, {90, 0, 70, 30}, {170, 0, 12, 30}
        };
        check_rects("container_overflow_small", &t, exp, 4);
    }

    /* 19. nested_grow_pct_child */
    lume_layout_tree_init(&t, nodes, rects, work, 136);
    {
        lume_layout_node_t r = make_box(400, 120);
        r.display = LUME_DISPLAY_FLEX; r.flex_flow = LUME_LAYOUT_FLOW_ROW;
        r.col_gap = 20;
        int32_t ri = lume_layout_tree_add(&t, LUME_LAYOUT_NONE, &r);
        lume_layout_node_t side = make_box(100, 100);
        lume_layout_tree_add(&t, ri, &side);
        lume_layout_node_t body; lume_layout_node_init(&body);
        body.h_mode = LUME_SIZE_PX; body.h_val = 100; body.flex_grow = 1;
        body.display = LUME_DISPLAY_FLEX; body.flex_flow = LUME_LAYOUT_FLOW_ROW;
        body.pad_left = 10; body.pad_right = 10;
        int32_t bi = lume_layout_tree_add(&t, ri, &body);
        lume_layout_node_t half; lume_layout_node_init(&half);
        half.w_mode = LUME_SIZE_PCT; half.w_val = LUME_LAYOUT_PCT(50);
        half.h_mode = LUME_SIZE_PX; half.h_val = 40;
        lume_layout_tree_add(&t, bi, &half);
        const lume_layout_rect_t exp[] = {
            {0, 0, 400, 120}, {0, 0, 100, 100}, {120, 0, 280, 100}, {130, 0, 130, 40}
        };
        check_rects("nested_grow_pct_child", &t, exp, 4);
    }

    /* 20. grow_zero_weight: all flex_grow == 0 */
    lume_layout_tree_init(&t, nodes, rects, work, 136);
    {
        lume_layout_node_t r = make_box(240, 60);
        r.display = LUME_DISPLAY_FLEX; r.flex_flow = LUME_LAYOUT_FLOW_ROW;
        r.justify_content = LUME_LAYOUT_ALIGN_SPACE_BETWEEN;
        int32_t ri = lume_layout_tree_add(&t, LUME_LAYOUT_NONE, &r);
        lume_layout_node_t a = make_box(50, 20), b = make_box(60, 20);
        lume_layout_tree_add(&t, ri, &a);
        lume_layout_tree_add(&t, ri, &b);
        const lume_layout_rect_t exp[] = {
            {0, 0, 240, 60}, {0, 0, 50, 20}, {180, 0, 60, 20}
        };
        check_rects("grow_zero_weight", &t, exp, 3);
    }

    /* 21. row_stretch_vs_auto */
    lume_layout_tree_init(&t, nodes, rects, work, 136);
    {
        lume_layout_node_t r = make_box(300, 100);
        r.display = LUME_DISPLAY_FLEX; r.flex_flow = LUME_LAYOUT_FLOW_ROW;
        r.align_items = LUME_LAYOUT_CROSS_STRETCH;
        r.pad_top = 10; r.pad_bottom = 10; r.col_gap = 10;
        int32_t ri = lume_layout_tree_add(&t, LUME_LAYOUT_NONE, &r);
        lume_layout_node_t a; lume_layout_node_init(&a);
        a.w_mode = LUME_SIZE_PX; a.w_val = 60;
        lume_layout_node_t b; lume_layout_node_init(&b);
        b.w_mode = LUME_SIZE_PX; b.w_val = 60; b.h_mode = LUME_SIZE_CONTENT; b.pad_top = 5; b.pad_bottom = 5;
        lume_layout_node_t c = make_box(60, 30);
        lume_layout_tree_add(&t, ri, &a);
        lume_layout_tree_add(&t, ri, &b);
        lume_layout_tree_add(&t, ri, &c);
        const lume_layout_rect_t exp[] = {
            {0, 0, 300, 100}, {0, 10, 60, 80}, {70, 10, 60, 10}, {140, 10, 60, 30}
        };
        check_rects("row_stretch_vs_auto", &t, exp, 4);
    }

    /* 22. wrap_with_grow */
    lume_layout_tree_init(&t, nodes, rects, work, 136);
    {
        lume_layout_node_t r = make_box(200, 160);
        r.display = LUME_DISPLAY_FLEX; r.flex_flow = LUME_LAYOUT_FLOW_ROW_WRAP;
        r.col_gap = 10; r.row_gap = 10;
        int32_t ri = lume_layout_tree_add(&t, LUME_LAYOUT_NONE, &r);
        lume_layout_node_t a = make_box(60, 30);
        lume_layout_node_t g = make_box(0, 30); g.flex_grow = 1; g.min_w = 50;
        lume_layout_node_t b = make_box(120, 30), c = make_box(70, 30);
        lume_layout_tree_add(&t, ri, &a);
        lume_layout_tree_add(&t, ri, &g);
        lume_layout_tree_add(&t, ri, &b);
        lume_layout_tree_add(&t, ri, &c);
        const lume_layout_rect_t exp[] = {
            {0, 0, 200, 160}, {0, 0, 60, 30}, {70, 0, 130, 30},
            {0, 40, 120, 30}, {130, 40, 70, 30}
        };
        check_rects("wrap_with_grow", &t, exp, 5);
    }

    /* 23. wrap_auto_suppressed */
    lume_layout_tree_init(&t, nodes, rects, work, 136);
    {
        lume_layout_node_t root = make_box(480, 480);
        int32_t ri = lume_layout_tree_add(&t, LUME_LAYOUT_NONE, &root);
        lume_layout_node_t c; lume_layout_node_init(&c);
        c.w_mode = LUME_SIZE_CONTENT; c.h_mode = LUME_SIZE_CONTENT;
        c.display = LUME_DISPLAY_FLEX; c.flex_flow = LUME_LAYOUT_FLOW_ROW_WRAP;
        c.col_gap = 10;
        int32_t ci = lume_layout_tree_add(&t, ri, &c);
        lume_layout_node_t a = make_box(100, 30), b = make_box(100, 30), d = make_box(100, 30);
        lume_layout_tree_add(&t, ci, &a);
        lume_layout_tree_add(&t, ci, &b);
        lume_layout_tree_add(&t, ci, &d);
        const lume_layout_rect_t exp[] = {
            {0, 0, 480, 480}, {0, 0, 320, 30},
            {0, 0, 100, 30}, {110, 0, 100, 30}, {220, 0, 100, 30}
        };
        check_rects("wrap_auto_suppressed", &t, exp, 5);
    }

    /* 24. hidden_child_skipped */
    lume_layout_tree_init(&t, nodes, rects, work, 136);
    {
        lume_layout_node_t r = make_box(200, 60);
        r.display = LUME_DISPLAY_FLEX; r.flex_flow = LUME_LAYOUT_FLOW_ROW;
        r.col_gap = 10;
        int32_t ri = lume_layout_tree_add(&t, LUME_LAYOUT_NONE, &r);
        lume_layout_node_t a = make_box(40, 20);
        lume_layout_node_t h = make_box(50, 20); h.flags |= LUME_LAYOUT_F_HIDDEN;
        lume_layout_node_t b = make_box(40, 20);
        lume_layout_tree_add(&t, ri, &a);
        lume_layout_tree_add(&t, ri, &h);
        lume_layout_tree_add(&t, ri, &b);
        const lume_layout_rect_t exp[] = {
            {0, 0, 200, 60}, {0, 0, 40, 20}, {0, 0, 0, 0}, {50, 0, 40, 20}
        };
        check_rects("hidden_child_skipped", &t, exp, 4);
    }

    /* 25. anchor_outside_sides */
    lume_layout_tree_init(&t, nodes, rects, work, 136);
    {
        lume_layout_node_t r = make_box(400, 400);
        int32_t ri = lume_layout_tree_add(&t, LUME_LAYOUT_NONE, &r);
        lume_layout_node_t base = make_box(100, 60);
        base.flags |= LUME_LAYOUT_F_HAS_ALIGN; base.align = LUME_ANCHOR_CENTER;
        int32_t bi = lume_layout_tree_add(&t, ri, &base);
        lume_layout_anchor_t anchors[4] = {
            LUME_ANCHOR_OUT_TOP_LEFT, LUME_ANCHOR_OUT_RIGHT_MID,
            LUME_ANCHOR_OUT_LEFT_BOTTOM, LUME_ANCHOR_CENTER
        };
        for (int i = 0; i < 4; i++) {
            lume_layout_node_t c = make_box(30, 20);
            c.flags |= LUME_LAYOUT_F_HAS_ALIGN;
            c.align = anchors[i]; c.align_target = bi;
            c.align_ofs_x = (i == 1) ? 5 : 0;
            c.align_ofs_y = (i == 0) ? -4 : 0;
            lume_layout_tree_add(&t, ri, &c);
        }
        const lume_layout_rect_t exp[] = {
            {0, 0, 400, 400}, {150, 170, 100, 60},
            {150, 146, 30, 20}, {255, 190, 30, 20}, {120, 210, 30, 20}, {185, 190, 30, 20}
        };
        check_rects("anchor_outside_sides", &t, exp, 6);
    }

    /* 26. non_flex_aligns */
    lume_layout_tree_init(&t, nodes, rects, work, 136);
    {
        lume_layout_node_t r = make_box(300, 200);
        r.pad_left = 10; r.pad_right = 10; r.pad_top = 8; r.pad_bottom = 8;
        int32_t ri = lume_layout_tree_add(&t, LUME_LAYOUT_NONE, &r);
        lume_layout_anchor_t als[5] = {
            LUME_ANCHOR_TOP_MID, LUME_ANCHOR_TOP_RIGHT,
            LUME_ANCHOR_LEFT_MID, LUME_ANCHOR_BOTTOM_LEFT, LUME_ANCHOR_BOTTOM_RIGHT
        };
        for (int i = 0; i < 5; i++) {
            lume_layout_node_t c = make_box(40, 20);
            c.flags |= LUME_LAYOUT_F_HAS_ALIGN; c.align = als[i];
            lume_layout_tree_add(&t, ri, &c);
        }
        const lume_layout_rect_t exp[] = {
            {0, 0, 300, 200},
            {130, 8, 40, 20}, {250, 8, 40, 20},
            {10, 90, 40, 20}, {10, 172, 40, 20}, {250, 172, 40, 20}
        };
        check_rects("non_flex_aligns", &t, exp, 6);
    }

    /* 27. column_grow_app_shell */
    lume_layout_tree_init(&t, nodes, rects, work, 136);
    {
        lume_layout_node_t r = make_box(480, 480);
        r.display = LUME_DISPLAY_FLEX; r.flex_flow = LUME_LAYOUT_FLOW_COLUMN;
        r.pad_left = 16; r.pad_right = 16; r.pad_top = 16; r.pad_bottom = 16;
        r.row_gap = 8; r.col_gap = 8;
        int32_t ri = lume_layout_tree_add(&t, LUME_LAYOUT_NONE, &r);
        lume_layout_node_t hdr; lume_layout_node_init(&hdr);
        hdr.w_mode = LUME_SIZE_PCT; hdr.w_val = LUME_LAYOUT_PCT(100);
        hdr.h_mode = LUME_SIZE_PX; hdr.h_val = 48;
        lume_layout_tree_add(&t, ri, &hdr);
        lume_layout_node_t body; lume_layout_node_init(&body);
        body.w_mode = LUME_SIZE_PCT; body.w_val = LUME_LAYOUT_PCT(100);
        body.flex_grow = 1;
        body.display = LUME_DISPLAY_FLEX; body.flex_flow = LUME_LAYOUT_FLOW_ROW;
        body.col_gap = 12;
        int32_t bi = lume_layout_tree_add(&t, ri, &body);
        lume_layout_node_t col1; lume_layout_node_init(&col1);
        col1.flex_grow = 1; col1.h_mode = LUME_SIZE_PCT; col1.h_val = LUME_LAYOUT_PCT(100);
        lume_layout_node_t col2; lume_layout_node_init(&col2);
        col2.flex_grow = 2; col2.h_mode = LUME_SIZE_PCT; col2.h_val = LUME_LAYOUT_PCT(100);
        lume_layout_tree_add(&t, bi, &col1);
        lume_layout_tree_add(&t, bi, &col2);
        lume_layout_node_t ftr; lume_layout_node_init(&ftr);
        ftr.w_mode = LUME_SIZE_PCT; ftr.w_val = LUME_LAYOUT_PCT(100);
        ftr.h_mode = LUME_SIZE_PX; ftr.h_val = 56;
        lume_layout_tree_add(&t, ri, &ftr);
        const lume_layout_rect_t exp[] = {
            {0, 0, 480, 480}, {16, 16, 448, 48}, {16, 72, 448, 328},
            {16, 72, 145, 328}, {173, 72, 290, 328}, {16, 408, 448, 56}
        };
        check_rects("column_grow_app_shell", &t, exp, 6);
    }

    /* 28. space_around_single */
    lume_layout_tree_init(&t, nodes, rects, work, 136);
    {
        lume_layout_node_t r = make_box(200, 60);
        r.display = LUME_DISPLAY_FLEX; r.flex_flow = LUME_LAYOUT_FLOW_ROW;
        r.justify_content = LUME_LAYOUT_ALIGN_SPACE_AROUND;
        r.align_items = LUME_LAYOUT_CROSS_CENTER;
        int32_t ri = lume_layout_tree_add(&t, LUME_LAYOUT_NONE, &r);
        lume_layout_node_t a = make_box(40, 20);
        lume_layout_tree_add(&t, ri, &a);
        const lume_layout_rect_t exp[] = {
            {0, 0, 200, 60}, {80, 20, 40, 20}
        };
        check_rects("space_around_single", &t, exp, 2);
    }

    /* 29. percent_fixed_point_bp (0.01% fixed-point integer precision) */
    lume_layout_tree_init(&t, nodes, rects, work, 136);
    {
        lume_layout_node_t r = make_box(300, 100);
        r.display = LUME_DISPLAY_FLEX; r.flex_flow = LUME_LAYOUT_FLOW_ROW;
        int32_t ri = lume_layout_tree_add(&t, LUME_LAYOUT_NONE, &r);
        lume_layout_node_t a; lume_layout_node_init(&a);
        a.w_mode = LUME_SIZE_PCT; a.w_val = 3333; /* 33.33% -> 99px */
        a.h_mode = LUME_SIZE_PX; a.h_val = 20;
        lume_layout_node_t b; lume_layout_node_init(&b);
        b.w_mode = LUME_SIZE_PCT; b.w_val = 6667; /* 66.67% -> 200px */
        b.h_mode = LUME_SIZE_PX; b.h_val = 20;
        lume_layout_tree_add(&t, ri, &a);
        lume_layout_tree_add(&t, ri, &b);
        const lume_layout_rect_t exp[] = {
            {0, 0, 300, 100}, {0, 0, 99, 20}, {99, 0, 200, 20}
        };
        check_rects("percent_fixed_point_bp", &t, exp, 3);
    }

    /* 30. intrinsic_image_and_draw_list: image intrinsic + draw-list handoff */
    lume_layout_tree_init(&t, nodes, rects, work, 136);
    {
        lume_layout_node_t r = make_box(128, 64);
        r.display = LUME_DISPLAY_FLEX; r.flex_flow = LUME_LAYOUT_FLOW_ROW;
        r.justify_content = LUME_LAYOUT_ALIGN_CENTER;
        r.align_items = LUME_LAYOUT_CROSS_CENTER;
        r.col_gap = 8;
        int32_t ri = lume_layout_tree_add(&t, LUME_LAYOUT_NONE, &r);
        lume_layout_node_t img; lume_layout_node_init(&img);
        img.kind = LUME_LAYOUT_NODE_IMAGE; img.intrinsic_w = 40; img.intrinsic_h = 32;
        lume_layout_node_t lbl; lume_layout_node_init(&lbl);
        lbl.kind = LUME_LAYOUT_NODE_TEXT; lbl.utf8 = "中"; lbl.font = &lume_font_14;
        lume_layout_tree_add(&t, ri, &img);
        lume_layout_tree_add(&t, ri, &lbl);
        const lume_layout_rect_t exp[] = {
            {0, 0, 128, 64}, {32, 16, 40, 32}, {80, 24, 16, 16}
        };
        check_rects("intrinsic_image_drawlist", &t, exp, 3);

        /* Verify solved rects drive K1/K2 draw-list executor directly */
        uint16_t fb[128 * 64];
        memset(fb, 0, sizeof(fb));
        lume_draw_cmd_t cmds[2];
        lume_draw_list_t dl;
        lume_render_init(&dl, cmds, 2);
        assert(lume_render_push(&dl, (lume_draw_cmd_t){
            .kind = LUME_DRAW_RECT, .x = rects[1].x, .y = rects[1].y,
            .w = rects[1].w, .h = rects[1].h, .color = 0xf800
        }) == 0);
        assert(lume_render_push(&dl, (lume_draw_cmd_t){
            .kind = LUME_DRAW_TEXT, .x = rects[2].x, .y = rects[2].y,
            .w = rects[2].w, .h = rects[2].h, .utf8 = "中",
            .font = &lume_font_14, .color = 0xffff
        }) == 0);
        lume_render_execute(&dl, fb, 128, 64, 128);
        assert(dl.dirty.valid && dl.dirty.x0 == 32 && dl.dirty.y0 == 16 &&
               dl.dirty.x1 == 96 && dl.dirty.y1 == 48);
        assert(fb[16 * 128 + 32] == 0xf800);
        puts("PASS draw_list_handoff            (rect + CJK text dirty union 32,16..96,48)");
        g_pass++;
    }

    /* 31. deep_tree_128_iterative: 128-level chain (zero recursion) */
    lume_layout_tree_init(&t, nodes, rects, work, 136);
    {
        int32_t parent = LUME_LAYOUT_NONE;
        for (int d = 0; d < 128; d++) {
            lume_layout_node_t n = make_box(400 - d * 2, 400 - d * 2);
            n.pad_left = 1; n.pad_top = 1;
            n.display = LUME_DISPLAY_FLEX; n.flex_flow = LUME_LAYOUT_FLOW_ROW;
            parent = lume_layout_tree_add(&t, parent, &n);
            assert(parent == d);
        }
        lume_layout_stats_t st;
        assert(lume_render_layout(&t, &st) == 0 && st.converged == 1);
        assert(rects[127].x == 127 && rects[127].y == 127 &&
               rects[127].w == 400 - 127 * 2 && rects[127].h == 400 - 127 * 2);
        printf("PASS deep_tree_128_iterative      (depth=128, leaf=(%d,%d,%d,%d), %d iters)\n",
               rects[127].x, rects[127].y, rects[127].w, rects[127].h, st.iterations);
        g_pass++;
    }

    /* 32. api_error_guards: NULL, empty tree, capacity overflow, bad parent */
    {
        lume_layout_stats_t st;
        assert(lume_render_layout(NULL, &st) == -1 && st.error == -1);
        lume_layout_tree_init(&t, nodes, rects, work, 2);
        assert(lume_render_layout(&t, &st) == 0 && st.converged == 1);
        lume_layout_node_t a = make_box(10, 10);
        assert(lume_layout_tree_add(&t, LUME_LAYOUT_NONE, &a) == 0);
        assert(lume_layout_tree_add(&t, 0, &a) == 1);
        assert(lume_layout_tree_add(&t, 0, &a) == -1); /* capacity=2 full */
        nodes[1].parent = 99;
        assert(lume_layout_tree_link(&t) == -2);
        puts("PASS api_error_guards             (NULL, empty, capacity, bad parent)");
        g_pass++;
    }

    printf("\nALL PASS: %d checks, 0 FAIL\n", g_pass);
    return 0;
}
