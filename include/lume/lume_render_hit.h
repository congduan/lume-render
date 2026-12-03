#ifndef LUME_RENDER_HIT_H
#define LUME_RENDER_HIT_H

#include <stddef.h>
#include <stdint.h>
#include "lume_render_layout.h"

/* K4: retained hit records + reverse paint-order hit testing. No bridge
 * output is wired here (K5); this is the host-verifiable half of the touch
 * pipeline. Flags mirror the existing LVGL bridge object wiring:
 *   lume_ui_bridge.c:apply_set_press / apply_set_gesture / gesture_obj_cb /
 *   transition overlay (top layer) and the CLICKABLE / EVENT_BUBBLE flags. */
#define LUME_HIT_F_CLICKABLE  (1u << 0)  /* LV_OBJ_FLAG_CLICKABLE */
#define LUME_HIT_F_PRESS      (1u << 1)  /* press_cb registered */
#define LUME_HIT_F_GESTURE    (1u << 2)  /* gesture_obj_cb registered */
#define LUME_HIT_F_SCROLLABLE (1u << 3)  /* LV_OBJ_FLAG_SCROLLABLE */
#define LUME_HIT_F_BUBBLE     (1u << 4)  /* LV_OBJ_FLAG_EVENT_BUBBLE */
#define LUME_HIT_F_VISIBLE    (1u << 5)  /* not hidden */
#define LUME_HIT_F_OVERLAY    (1u << 6)  /* top-layer transition cover */

/* Gesture stream kinds: lume_ui_bridge.c gesture_obj_cb sink records and
 * prelude.js __gestureStep input kinds. */
enum {
    LUME_HIT_EV_DOWN = 0,
    LUME_HIT_EV_MOVE = 1,
    LUME_HIT_EV_UP = 2,
    LUME_HIT_EV_SWIPE_DIR = 3,
};

/* Thresholds verbatim from prelude.js GESTURE and the bridge scroll latch.
 * Host tests assert these against the source text so they cannot drift. */
#define LUME_HIT_TAP_MOVE_PX   10
#define LUME_HIT_PAN_MIN_PX    12
#define LUME_HIT_SWIPE_MIN_PX  50
#define LUME_HIT_TAP_MAX_MS    400
#define LUME_HIT_LONGPRESS_MS  400

#define LUME_HIT_DIR_VERT 1u
#define LUME_HIT_DIR_HOR  2u

typedef struct {
    int32_t node_id;              /* wire node id (0 = screen) */
    int32_t parent;               /* parent record index, -1 = root */
    uint32_t hit_flags;
    int32_t paint_order;          /* depth-first sequence; higher = on top */
    int32_t scroll_dir;           /* LUME_HIT_DIR_* for scroll candidates */
    int32_t scroll_range_v;       /* content beyond an edge (>0 = scrollable) */
    int32_t scroll_range_h;
    lume_layout_rect_t bounds;    /* rect clipped by ancestors */
    lume_layout_rect_t scroll_clip; /* inherited scroll clip */
} lume_hit_node_t;

typedef struct {
    lume_hit_node_t *nodes;
    size_t count;
    size_t capacity;
} lume_hit_index_t;

/* Pointer state mirrors gesture_obj_cb: the DOWN target is latched (pointer
 * capture), and the scroll candidate is latched from the ancestor chain. */
typedef struct {
    int32_t target;
    int32_t scroll_owner;
    int32_t down_x, down_y;
    int32_t last_x, last_y;
    int32_t sum_x, sum_y;
    uint8_t scroll_axes;
    uint8_t active;
    uint8_t scrolled;
} lume_hit_pointer_t;

void lume_hit_index_init(lume_hit_index_t *idx,
                         lume_hit_node_t *nodes, size_t capacity);

/* Build hit records from solved K3 layout rects. Returns 0 on success,
 * negative on bad arguments or capacity overflow. Paint order is assigned
 * depth-first in sibling order (parents before children). */
int lume_hit_index_build(lume_hit_index_t *idx,
                         const lume_layout_tree_t *tree,
                         const lume_layout_rect_t *rects, size_t count);

/* Reverse paint-order hit test: topmost clickable node whose clipped bounds
 * contain the point. Returns a record index or -1. */
int lume_hit_test(const lume_hit_index_t *idx, int32_t x, int32_t y);

/* Nearest self-or-ancestor with all bits in WANT. Fills the bubble chain
 * (nearest first) up to chain_cap. Returns a record index or -1. */
int lume_hit_resolve(const lume_hit_index_t *idx, int from, uint32_t want,
                     int *chain, size_t chain_cap, size_t *chain_len);

/* Exact tap target: press_cb drops bubbled CLICKED copies, so only the hit
 * node itself receives a click. */
int lume_hit_click_target(const lume_hit_index_t *idx, int hit);

/* DOWN/MOVE/UP stream. Each returns the gesture target record (or -1).
 * MOVE sets *out_kind to DOWN/MOVE/UP and *out_cancelled on scroll capture;
 * UP always releases the latched target, never a node under the finger. */
int lume_hit_pointer_down(lume_hit_pointer_t *p, const lume_hit_index_t *idx,
                          int32_t x, int32_t y);
int lume_hit_pointer_move(lume_hit_pointer_t *p, const lume_hit_index_t *idx,
                          int32_t x, int32_t y,
                          int *out_kind, int *out_cancelled);
int lume_hit_pointer_up(lume_hit_pointer_t *p, const lume_hit_index_t *idx,
                        int32_t x, int32_t y,
                        int *out_kind, int *out_cancelled);

#endif
