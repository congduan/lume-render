/* K4 host golden tests: retained hit records, reverse paint-order hit test,
 * and down/move/up event redirection. The fixture and expected targets are
 * modeled on the existing LVGL path (lume_ui_bridge.c gesture_obj_cb /
 * press_cb / transition overlay), not invented. Compile:
 *
 *   gcc -std=c11 -O2 -Wall -Wextra -Werror \
 *     -I firmware/components/lume-render/include \
 *     -I firmware/components/lume-ui-bridge/include \
 *     tests/lume_render_hit.c \
 *     firmware/components/lume-render/{lume_render,lume_render_text,lume_render_font,lume_render_fonts,lume_render_layout,lume_render_hit}.c \
 *     -o /tmp/lume_render_hit && /tmp/lume_render_hit
 */
#include "lume_render_hit.h"
#include <assert.h>
#include <stdio.h>

#define CAP 8
static lume_layout_node_t ln[CAP];
static lume_layout_rect_t rects[CAP];
static lume_layout_work_t work[CAP];
static lume_hit_node_t hn[CAP];
static lume_layout_tree_t tree;
static lume_hit_index_t hitidx;
static int g_pass = 0;

#define CHECK(cond, name) do {                                              \
    assert(cond);                                                           \
    printf("PASS %s\n", name);                                              \
    g_pass++;                                                               \
} while (0)

#define F_PRESS_FLAGS (LUME_HIT_F_CLICKABLE | LUME_HIT_F_PRESS | \
                       LUME_HIT_F_GESTURE | LUME_HIT_F_BUBBLE | \
                       LUME_HIT_F_VISIBLE)

static void add_node(int32_t parent, int32_t id, uint32_t flags,
                     int32_t x, int32_t y, int32_t w, int32_t h,
                     uint8_t sdir, int32_t srange)
{
    lume_layout_node_t n;
    int32_t i;
    lume_layout_node_init(&n);
    n.node_id = id;
    n.hit_flags = flags;
    n.scroll_dir = sdir;
    n.scroll_range_v = (sdir & LUME_HIT_DIR_VERT) ? srange : 0;
    n.scroll_range_h = (sdir & LUME_HIT_DIR_HOR) ? srange : 0;
    i = lume_layout_tree_add(&tree, parent, &n);
    assert(i >= 0 && (size_t)i < CAP);
    rects[i].x = x; rects[i].y = y; rects[i].w = w; rects[i].h = h;
}

static void setup(size_t count)
{
    int i;
    for (i = 0; i < CAP; i++) {
        lume_layout_node_init(&ln[i]);
        rects[i].x = 0; rects[i].y = 0; rects[i].w = 0; rects[i].h = 0;
    }
    lume_layout_tree_init(&tree, ln, rects, work, CAP);
    /* Pre-order: screen, scroll list, its three cells (one clipped out),
     * a top button, then the transition overlay. */
    add_node(LUME_LAYOUT_NONE, 0,
             LUME_HIT_F_CLICKABLE | LUME_HIT_F_GESTURE |
             LUME_HIT_F_BUBBLE | LUME_HIT_F_VISIBLE,
             0, 0, 480, 480, 0, 0);
    add_node(0, 10,
             LUME_HIT_F_CLICKABLE | LUME_HIT_F_GESTURE | LUME_HIT_F_BUBBLE |
             LUME_HIT_F_VISIBLE | LUME_HIT_F_SCROLLABLE,
             10, 10, 200, 400, LUME_HIT_DIR_VERT, 300);
    add_node(1, 11, F_PRESS_FLAGS, 20, 20, 180, 60, 0, 0);
    add_node(1, 12, F_PRESS_FLAGS, 20, 90, 180, 60, 0, 0);
    add_node(1, 13, F_PRESS_FLAGS, 20, 1000, 180, 60, 0, 0);
    add_node(0, 20, F_PRESS_FLAGS, 300, 300, 100, 60, 0, 0);
    add_node(LUME_LAYOUT_NONE, -1,
             LUME_HIT_F_CLICKABLE | LUME_HIT_F_VISIBLE | LUME_HIT_F_OVERLAY,
             0, 0, 480, 480, 0, 0);
    assert(lume_layout_tree_link(&tree) == 0);
    lume_hit_index_init(&hitidx, hn, CAP);
    assert(lume_hit_index_build(&hitidx, &tree, rects, count) == 0);
}

static int node_id(int i)
{
    return i >= 0 ? hn[i].node_id : -1;
}

int main(void)
{
    lume_hit_pointer_t p;
    int chain[8];
    size_t chain_len = 0;
    int t, kind, cancelled;

    /* --- thresholds cannot drift from prelude.js GESTURE ---------------- */
    CHECK(LUME_HIT_TAP_MOVE_PX == 10 && LUME_HIT_PAN_MIN_PX == 12 &&
          LUME_HIT_SWIPE_MIN_PX == 50 && LUME_HIT_TAP_MAX_MS == 400 &&
          LUME_HIT_LONGPRESS_MS == 400,
          "gesture thresholds match prelude GESTURE constants");

    /* --- down/move/up on the deepest overlapping node ------------------- */
    setup(6);  /* no overlay */
    t = lume_hit_test(&hitidx, 40, 40);
    CHECK(node_id(t) == 11 && hn[t].paint_order > hn[1].paint_order,
          "reverse paint order picks deepest child over screen/list");
    CHECK(lume_hit_click_target(&hitidx, t) == t,
          "exact node with press handler is the click target");
    t = lume_hit_pointer_down(&p, &hitidx, 40, 40);
    CHECK(node_id(t) == 11 && p.scroll_owner == 1 && !p.scrolled,
          "DOWN targets cell A and latches scrollable list ancestor");
    t = lume_hit_pointer_move(&p, &hitidx, 42, 43, &kind, &cancelled);
    CHECK(node_id(t) == 11 && kind == LUME_HIT_EV_MOVE && !cancelled,
          "MOVE under scroll limit reaches the latched node");
    t = lume_hit_pointer_up(&p, &hitidx, 42, 43, &kind, &cancelled);
    CHECK(node_id(t) == 11 && kind == LUME_HIT_EV_UP && !cancelled,
          "UP releases to the latched node without cancel");

    /* --- sibling later in paint order wins overlap ---------------------- */
    t = lume_hit_test(&hitidx, 320, 320);
    CHECK(node_id(t) == 20,
          "top button wins over screen by reverse paint order");
    t = lume_hit_test(&hitidx, 40, 100);
    CHECK(node_id(t) == 12, "second cell wins at its own bounds");

    /* --- scroll capture: 10px latch suppresses MOVE, UP cancelled ------- */
    t = lume_hit_pointer_down(&p, &hitidx, 40, 100);
    CHECK(node_id(t) == 12 && p.scroll_owner == 1,
          "DOWN on cell B latches vertical scroll candidate");
    t = lume_hit_pointer_move(&p, &hitidx, 40, 89, &kind, &cancelled);
    CHECK(node_id(t) == 12 && kind == -1 && cancelled && p.scrolled,
          "drag past 10px latch captured by scroll: MOVE suppressed");
    t = lume_hit_pointer_move(&p, &hitidx, 40, 80, &kind, &cancelled);
    CHECK(kind == -1 && cancelled, "later MOVE stays suppressed while scrolled");
    t = lume_hit_pointer_up(&p, &hitidx, 40, 80, &kind, &cancelled);
    CHECK(node_id(t) == 12 && kind == LUME_HIT_EV_UP && cancelled,
          "UP still releases to latched node with cancelled flag");

    /* --- pointer release outside the target keeps the latched target ---- */
    t = lume_hit_pointer_down(&p, &hitidx, 320, 320);
    CHECK(node_id(t) == 20, "DOWN on top button latches it");
    t = lume_hit_pointer_move(&p, &hitidx, 15, 15, &kind, &cancelled);
    CHECK(node_id(t) == 20 && kind == LUME_HIT_EV_MOVE,
          "MOVE outside target stays with latched button");
    t = lume_hit_pointer_up(&p, &hitidx, 15, 15, &kind, &cancelled);
    CHECK(node_id(t) == 20 && kind == LUME_HIT_EV_UP && !cancelled,
          "UP outside target still releases to latched button");

    /* --- scroll clip removes an off-viewport child ---------------------- */
    t = lume_hit_test(&hitidx, 40, 450);
    CHECK(node_id(t) == 0 && hn[4].bounds.w == 0,
          "clipped-out cell cannot be hit; falls through to screen");
    t = lume_hit_resolve(&hitidx, 2, LUME_HIT_F_GESTURE,
                         chain, 8, &chain_len);
    CHECK(node_id(t) == 11 && chain_len == 1,
          "resolve stops at deepest gesture owner");

    /* --- transition overlay consumes the whole screen ------------------- */
    setup(7);  /* overlay present, topmost */
    t = lume_hit_test(&hitidx, 320, 320);
    CHECK(t == 6 && (hn[t].hit_flags & LUME_HIT_F_OVERLAY),
          "transition overlay is the topmost hit target");
    CHECK(lume_hit_click_target(&hitidx, t) == -1 &&
          lume_hit_pointer_down(&p, &hitidx, 320, 320) == -1,
          "overlay with no handler consumes touch without posting events");

    printf("lume_render_hit: %d checks PASS\n", g_pass);
    return 0;
}
