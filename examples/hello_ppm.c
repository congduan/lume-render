/*
 * Minimal standalone lume-render host example (zero malloc, pure integer math).
 *
 * Demonstrates:
 *   - Declarative flex layout (lume_render_layout)
 *   - Draw-list emission: rounded cards, anti-aliased gauge arc, UTF-8 text
 *   - Y-X banded damage tracking (lume_damage_to_bands + lume_render_execute_bands)
 *   - Platform abstraction hooks (lume_plat_now_us / lume_plat_flush_rect / lume_plat_log)
 *   - Binary P6 PPM export via platform/host
 */
#include "lume/hit.h"
#include "lume/layout.h"
#include "lume/render.h"
#include "lume_plat_host.h"

#include <stdio.h>
#include <string.h>

#define SCREEN_W 480
#define SCREEN_H 480

static uint16_t s_backbuf[SCREEN_W * SCREEN_H];
static uint16_t s_display[SCREEN_W * SCREEN_H];

static uint16_t rgb565(uint8_t r, uint8_t g, uint8_t b)
{
    return (uint16_t)(((uint16_t)(r >> 3) << 11) |
                      ((uint16_t)(g >> 2) << 5) |
                      (uint16_t)(b >> 3));
}

int main(int argc, char **argv)
{
    const char *out_path = (argc > 1 && argv[1][0] != '\0') ? argv[1] : "hello.ppm";

    lume_plat_host_t host;
    lume_plat_host_init(&host, s_display, SCREEN_W, SCREEN_H, SCREEN_W);

    int64_t t0 = lume_plat_now_us();

    /* 1. Build a static flex layout tree (zero heap allocation). */
    lume_layout_node_t nodes[8];
    lume_layout_rect_t rects[8];
    lume_layout_work_t work[8];
    lume_layout_tree_t tree;
    lume_layout_tree_init(&tree, nodes, rects, work, 8);

    lume_layout_node_t root;
    lume_layout_node_init(&root);
    root.kind = LUME_LAYOUT_NODE_VIEW;
    root.w_mode = LUME_SIZE_PX; root.w_val = SCREEN_W;
    root.h_mode = LUME_SIZE_PX; root.h_val = SCREEN_H;
    root.display = LUME_DISPLAY_FLEX;
    root.flex_flow = LUME_LAYOUT_FLOW_COLUMN;
    root.align_items = LUME_LAYOUT_CROSS_CENTER;
    root.pad_top = 24; root.pad_bottom = 24;
    root.pad_left = 24; root.pad_right = 24;
    root.row_gap = 18;
    int32_t root_i = lume_layout_tree_add(&tree, LUME_LAYOUT_NONE, &root);

    /* Header bar */
    lume_layout_node_t hdr;
    lume_layout_node_init(&hdr);
    hdr.kind = LUME_LAYOUT_NODE_VIEW;
    hdr.w_mode = LUME_SIZE_PX; hdr.w_val = 432;
    hdr.h_mode = LUME_SIZE_PX; hdr.h_val = 56;
    int32_t hdr_i = lume_layout_tree_add(&tree, root_i, &hdr);

    /* Center gauge card */
    lume_layout_node_t gauge;
    lume_layout_node_init(&gauge);
    gauge.kind = LUME_LAYOUT_NODE_VIEW;
    gauge.w_mode = LUME_SIZE_PX; gauge.w_val = 432;
    gauge.h_mode = LUME_SIZE_PX; gauge.h_val = 236;
    int32_t gauge_i = lume_layout_tree_add(&tree, root_i, &gauge);

    /* Bottom stat row */
    lume_layout_node_t row;
    lume_layout_node_init(&row);
    row.kind = LUME_LAYOUT_NODE_VIEW;
    row.w_mode = LUME_SIZE_PX; row.w_val = 432;
    row.h_mode = LUME_SIZE_PX; row.h_val = 104;
    row.display = LUME_DISPLAY_FLEX;
    row.flex_flow = LUME_LAYOUT_FLOW_ROW;
    row.justify_content = LUME_LAYOUT_ALIGN_SPACE_BETWEEN;
    row.col_gap = 16;
    int32_t row_i = lume_layout_tree_add(&tree, root_i, &row);

    lume_layout_node_t stat;
    lume_layout_node_init(&stat);
    stat.kind = LUME_LAYOUT_NODE_VIEW;
    stat.w_mode = LUME_SIZE_PX; stat.w_val = 208;
    stat.h_mode = LUME_SIZE_PX; stat.h_val = 104;
    int32_t stat_l = lume_layout_tree_add(&tree, row_i, &stat);
    int32_t stat_r = lume_layout_tree_add(&tree, row_i, &stat);

    lume_layout_stats_t lstats;
    if (lume_render_layout(&tree, &lstats) != 0 || !lstats.converged) {
        lume_plat_log(LUME_LOG_ERROR, "hello", "layout failed (err=%d)", lstats.error);
        return 1;
    }

    /* 2. Emit draw-list commands into a caller-owned static buffer. */
    lume_draw_cmd_t cmd_buf[32];
    lume_draw_list_t list;
    lume_render_init(&list, cmd_buf, 32);

    const uint16_t c_bg      = rgb565(12, 16, 26);
    const uint16_t c_card    = rgb565(26, 34, 52);
    const uint16_t c_track   = rgb565(48, 60, 86);
    const uint16_t c_cyan    = rgb565(56, 210, 240);
    const uint16_t c_emerald = rgb565(52, 211, 153);
    const uint16_t c_text    = rgb565(240, 246, 255);
    const uint16_t c_muted   = rgb565(148, 163, 184);

    /* Background */
    lume_render_push(&list, (lume_draw_cmd_t){
        .kind = LUME_DRAW_RECT, .x = 0, .y = 0, .w = SCREEN_W, .h = SCREEN_H,
        .color = c_bg,
    });

    /* Header card + title */
    lume_render_push(&list, (lume_draw_cmd_t){
        .kind = LUME_DRAW_ROUNDED_RECT,
        .x = rects[hdr_i].x, .y = rects[hdr_i].y,
        .w = rects[hdr_i].w, .h = rects[hdr_i].h,
        .radius = 16, .color = c_card,
    });
    lume_render_push(&list, (lume_draw_cmd_t){
        .kind = LUME_DRAW_TEXT,
        .x = rects[hdr_i].x + 20, .y = rects[hdr_i].y + 18,
        .w = rects[hdr_i].w - 40, .h = 24,
        .color = c_text, .utf8 = "LUME-RENDER  0-MALLOC 2D",
        .font = &lume_font_20, .text_mode = LUME_TEXT_CLIP,
        .text_align = LUME_TEXT_CENTER,
    });

    /* Gauge card + anti-aliased arcs + readout */
    lume_render_push(&list, (lume_draw_cmd_t){
        .kind = LUME_DRAW_ROUNDED_RECT,
        .x = rects[gauge_i].x, .y = rects[gauge_i].y,
        .w = rects[gauge_i].w, .h = rects[gauge_i].h,
        .radius = 20, .color = c_card,
    });
    int32_t gcx = rects[gauge_i].x + rects[gauge_i].w / 2;
    int32_t gcy = rects[gauge_i].y + rects[gauge_i].h / 2 + 12;
    lume_render_push(&list, (lume_draw_cmd_t){
        .kind = LUME_DRAW_ARC, .x = gcx, .y = gcy, .w = 88, .h = 12,
        .from_deg = 135, .to_deg = 405, .color = c_track,
    });
    lume_render_push(&list, (lume_draw_cmd_t){
        .kind = LUME_DRAW_ARC, .x = gcx, .y = gcy, .w = 88, .h = 12,
        .from_deg = 135, .to_deg = 345, .color = c_cyan,
    });
    lume_render_push(&list, (lume_draw_cmd_t){
        .kind = LUME_DRAW_TEXT,
        .x = gcx - 90, .y = gcy - 22, .w = 180, .h = 36,
        .color = c_text, .utf8 = "2.7x",
        .font = &lume_font_32, .text_mode = LUME_TEXT_CLIP,
        .text_align = LUME_TEXT_CENTER,
    });
    lume_render_push(&list, (lume_draw_cmd_t){
        .kind = LUME_DRAW_TEXT,
        .x = gcx - 120, .y = gcy + 26, .w = 240, .h = 20,
        .color = c_muted, .utf8 = "INTEGER RGB565 ENGINE",
        .font = &lume_font_14, .text_mode = LUME_TEXT_CLIP,
        .text_align = LUME_TEXT_CENTER,
    });

    /* Two bottom stat cards */
    lume_render_push(&list, (lume_draw_cmd_t){
        .kind = LUME_DRAW_ROUNDED_RECT,
        .x = rects[stat_l].x, .y = rects[stat_l].y,
        .w = rects[stat_l].w, .h = rects[stat_l].h,
        .radius = 16, .color = c_card,
    });
    lume_render_push(&list, (lume_draw_cmd_t){
        .kind = LUME_DRAW_TEXT,
        .x = rects[stat_l].x + 16, .y = rects[stat_l].y + 20,
        .w = rects[stat_l].w - 32, .h = 20,
        .color = c_muted, .utf8 = "DIRAM DELTA",
        .font = &lume_font_14, .text_mode = LUME_TEXT_CLIP,
        .text_align = LUME_TEXT_LEFT,
    });
    lume_render_push(&list, (lume_draw_cmd_t){
        .kind = LUME_DRAW_TEXT,
        .x = rects[stat_l].x + 16, .y = rects[stat_l].y + 48,
        .w = rects[stat_l].w - 32, .h = 36,
        .color = c_emerald, .utf8 = "-41%",
        .font = &lume_font_32, .text_mode = LUME_TEXT_CLIP,
        .text_align = LUME_TEXT_LEFT,
    });

    lume_render_push(&list, (lume_draw_cmd_t){
        .kind = LUME_DRAW_ROUNDED_RECT,
        .x = rects[stat_r].x, .y = rects[stat_r].y,
        .w = rects[stat_r].w, .h = rects[stat_r].h,
        .radius = 16, .color = c_card,
    });
    lume_render_push(&list, (lume_draw_cmd_t){
        .kind = LUME_DRAW_TEXT,
        .x = rects[stat_r].x + 16, .y = rects[stat_r].y + 20,
        .w = rects[stat_r].w - 32, .h = 20,
        .color = c_muted, .utf8 = "HEAP ALLOCS",
        .font = &lume_font_14, .text_mode = LUME_TEXT_CLIP,
        .text_align = LUME_TEXT_LEFT,
    });
    lume_render_push(&list, (lume_draw_cmd_t){
        .kind = LUME_DRAW_TEXT,
        .x = rects[stat_r].x + 16, .y = rects[stat_r].y + 48,
        .w = rects[stat_r].w - 32, .h = 36,
        .color = c_cyan, .utf8 = "0 B",
        .font = &lume_font_32, .text_mode = LUME_TEXT_CLIP,
        .text_align = LUME_TEXT_LEFT,
    });

    /* 3. Convert damage to Y-X non-overlapping bands, execute, and flush. */
    lume_damage_t dmg;
    lume_damage_reset(&dmg);
    lume_damage_add(&dmg, 0, 0, SCREEN_W, SCREEN_H, SCREEN_W, SCREEN_H);
    lume_damage_align2(&dmg, SCREEN_W, SCREEN_H);

    lume_damage_bands_t bands;
    lume_damage_to_bands(&dmg, &bands, SCREEN_W, SCREEN_H);
    lume_damage_bands_compact(&bands);
    lume_render_execute_bands(&list, s_backbuf, SCREEN_W, SCREEN_H, SCREEN_W, &bands);

    for (int i = 0; i < bands.count; i++) {
        const lume_render_dirty_t *r = &bands.rects[i];
        lume_plat_flush_rect(s_backbuf, SCREEN_W, r->x0, r->y0, r->x1, r->y1);
    }

    int64_t elapsed_us = lume_plat_now_us() - t0;
    if (lume_plat_host_write_ppm(out_path, s_display, SCREEN_W, SCREEN_H, SCREEN_W) != 0) {
        lume_plat_log(LUME_LOG_ERROR, "hello", "failed to write %s", out_path);
        return 1;
    }

    lume_plat_log(LUME_LOG_INFO, "hello",
                  "wrote %s (%dx%d, %d cmds, %d bands, %llu px flushed, %lld us)",
                  out_path, SCREEN_W, SCREEN_H, (int)list.count, bands.count,
                  (unsigned long long)host.flushed_pixels, (long long)elapsed_us);
    return 0;
}
