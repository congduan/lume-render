#ifndef LUME_RENDER_LAYOUT_H
#define LUME_RENDER_LAYOUT_H

#include <stddef.h>
#include <stdint.h>
#include "lume_render.h"

/* 0.01% fixed-point scale (100% = 10000 basis points; pure integer math). */
#define LUME_LAYOUT_PCT_SCALE 10000
#define LUME_LAYOUT_PCT(p)    ((int32_t)(p) * 100)

/* Bounded pass limit to settle nested content/grow/percent chains and cycles. */
#define LUME_LAYOUT_MAX_ITERS 6

/* Sentinel index meaning "no node / root / parent". */
#define LUME_LAYOUT_NONE      (-1)

/* Default box size matching LVGL LV_DPI_DEF when VIEW/ARC has no explicit size. */
#define LUME_LAYOUT_DEFAULT_PX 130

typedef enum {
    LUME_LAYOUT_NODE_VIEW = 0,
    LUME_LAYOUT_NODE_TEXT,
    LUME_LAYOUT_NODE_BUTTON,
    LUME_LAYOUT_NODE_CANVAS,
    LUME_LAYOUT_NODE_IMAGE,
    LUME_LAYOUT_NODE_ARC,
} lume_layout_kind_t;

typedef enum {
    LUME_SIZE_DEFAULT = 0, /* VIEW/ARC: DEFAULT_PX (stretchable); TEXT/BTN/IMG: CONTENT */
    LUME_SIZE_PX,          /* fixed pixel dimension */
    LUME_SIZE_PCT,         /* 0.01% fixed-point of parent content box minus own margins */
    LUME_SIZE_CONTENT,     /* auto / LV_SIZE_CONTENT (explicit; resists cross stretch) */
} lume_size_mode_t;

typedef enum {
    LUME_DISPLAY_NONE = 0,
    LUME_DISPLAY_FLEX,
} lume_layout_display_t;

typedef enum {
    LUME_LAYOUT_FLOW_ROW = 0,
    LUME_LAYOUT_FLOW_COLUMN,
    LUME_LAYOUT_FLOW_ROW_WRAP,
    LUME_LAYOUT_FLOW_COLUMN_WRAP,
} lume_layout_flow_t;

typedef enum {
    LUME_LAYOUT_ALIGN_START = 0,
    LUME_LAYOUT_ALIGN_END,
    LUME_LAYOUT_ALIGN_CENTER,
    LUME_LAYOUT_ALIGN_SPACE_BETWEEN,
    LUME_LAYOUT_ALIGN_SPACE_AROUND,
    LUME_LAYOUT_ALIGN_SPACE_EVENLY,
} lume_layout_main_align_t;

typedef enum {
    LUME_LAYOUT_CROSS_START = 0,
    LUME_LAYOUT_CROSS_END,
    LUME_LAYOUT_CROSS_CENTER,
    LUME_LAYOUT_CROSS_STRETCH,
} lume_layout_cross_align_t;

/* Matches lume_align_t wire ordering (0..20) in lume_ui_bridge.h. */
typedef enum {
    LUME_ANCHOR_NONE = -1,
    LUME_ANCHOR_CENTER = 0,
    LUME_ANCHOR_TOP_LEFT,
    LUME_ANCHOR_TOP_MID,
    LUME_ANCHOR_TOP_RIGHT,
    LUME_ANCHOR_BOTTOM_MID,
    LUME_ANCHOR_BOTTOM_LEFT,
    LUME_ANCHOR_BOTTOM_RIGHT,
    LUME_ANCHOR_LEFT_MID,
    LUME_ANCHOR_RIGHT_MID,
    LUME_ANCHOR_OUT_TOP_LEFT,
    LUME_ANCHOR_OUT_TOP_MID,
    LUME_ANCHOR_OUT_TOP_RIGHT,
    LUME_ANCHOR_OUT_BOTTOM_LEFT,
    LUME_ANCHOR_OUT_BOTTOM_MID,
    LUME_ANCHOR_OUT_BOTTOM_RIGHT,
    LUME_ANCHOR_OUT_LEFT_TOP,
    LUME_ANCHOR_OUT_LEFT_MID,
    LUME_ANCHOR_OUT_LEFT_BOTTOM,
    LUME_ANCHOR_OUT_RIGHT_TOP,
    LUME_ANCHOR_OUT_RIGHT_MID,
    LUME_ANCHOR_OUT_RIGHT_BOTTOM,
} lume_layout_anchor_t;

#define LUME_LAYOUT_F_HIDDEN        (1u << 0)
#define LUME_LAYOUT_F_IGNORE_LAYOUT (1u << 1)
#define LUME_LAYOUT_F_HAS_MAX_W     (1u << 2)
#define LUME_LAYOUT_F_HAS_MAX_H     (1u << 3)
#define LUME_LAYOUT_F_TR_X_PCT      (1u << 4)
#define LUME_LAYOUT_F_TR_Y_PCT      (1u << 5)
#define LUME_LAYOUT_F_HAS_ALIGN     (1u << 6)

/* Solved absolute rectangle per node, directly usable by lume_draw_cmd_t. */
typedef struct {
    int32_t x, y, w, h;
} lume_layout_rect_t;

typedef struct {
    int32_t parent;
    int32_t first_child;
    int32_t next_sibling;

    /* K4: retained hit/event state, aligned with the bridge wire ids. */
    int32_t node_id;              /* wire id (0 = screen); -1 = unset */
    uint32_t hit_flags;           /* LUME_HIT_F_* from lume_render_hit.h */
    int32_t paint_order;          /* depth-first sequence; higher = on top */
    lume_layout_rect_t scroll_clip; /* nearest ancestor scroll clip (abs) */
    lume_layout_rect_t hit_bounds;  /* solved rect clipped by ancestors */
    uint8_t scroll_dir;             /* K4: 1 = vertical, 2 = horizontal */
    int32_t scroll_range_v;         /* K4: content beyond an edge */
    int32_t scroll_range_h;

    lume_layout_kind_t kind;
    uint32_t flags;

    lume_size_mode_t w_mode, h_mode;
    int32_t w_val, h_val;
    int32_t min_w, max_w;
    int32_t min_h, max_h;

    int32_t intrinsic_w, intrinsic_h;
    const char *utf8;
    const lume_font_t *font;
    lume_text_mode_t text_mode;

    int32_t pad_top, pad_right, pad_bottom, pad_left;
    int32_t margin_top, margin_right, margin_bottom, margin_left;
    int32_t border_width;
    int32_t scroll_x, scroll_y;

    lume_layout_display_t display;
    lume_layout_flow_t flex_flow;
    lume_layout_main_align_t justify_content;
    lume_layout_cross_align_t align_items;
    int32_t row_gap, col_gap;
    uint8_t flex_grow;

    int32_t x, y;
    int32_t translate_x, translate_y;
    lume_layout_anchor_t align;
    int32_t align_target;
    int32_t align_ofs_x, align_ofs_y;
} lume_layout_node_t;

/* Caller-owned per-node working state (zero malloc, zero recursion). */
typedef struct {
    int32_t grow_final;
    uint8_t grow_clamped;
    uint8_t w_layout;
    uint8_t h_layout;
    uint8_t in_tree;
} lume_layout_work_t;

typedef struct {
    lume_layout_node_t *nodes;
    lume_layout_rect_t *rects;
    lume_layout_work_t *work;
    size_t count;
    size_t capacity;
    int32_t root;
} lume_layout_tree_t;

typedef struct {
    int iterations;
    int converged;
    int error;
} lume_layout_stats_t;

void lume_layout_node_init(lume_layout_node_t *node);
void lume_layout_tree_init(lume_layout_tree_t *tree,
                           lume_layout_node_t *nodes,
                           lume_layout_rect_t *rects,
                           lume_layout_work_t *work,
                           size_t capacity);
int32_t lume_layout_tree_add(lume_layout_tree_t *tree, int32_t parent,
                             const lume_layout_node_t *node);
int lume_layout_tree_link(lume_layout_tree_t *tree);
int lume_render_layout(lume_layout_tree_t *tree, lume_layout_stats_t *stats);

#endif
