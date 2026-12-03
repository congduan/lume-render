/* K4: retained hit records + reverse paint-order hit testing + event
 * redirection. Freestanding (no LVGL / ESP-IDF), host-compilable. The event
 * rules mirror lume_ui_bridge.c gesture_obj_cb / press_cb / transition
 * overlay; gesture thresholds mirror prelude.js GESTURE. Nothing here posts
 * to the bridge -- K5 owns that wiring. */
#include "lume_render_hit.h"

#define LUME_HIT_BAD_ARG  (-1)
#define LUME_HIT_BAD_CAP  (-2)

static lume_layout_rect_t rect_intersect(lume_layout_rect_t a,
                                         lume_layout_rect_t b)
{
    lume_layout_rect_t out;
    int32_t x1 = a.x > b.x ? a.x : b.x;
    int32_t y1 = a.y > b.y ? a.y : b.y;
    int32_t x2 = (a.x + a.w) < (b.x + b.w) ? (a.x + a.w) : (b.x + b.w);
    int32_t y2 = (a.y + a.h) < (b.y + b.h) ? (a.y + a.h) : (b.y + b.h);
    if (x2 <= x1 || y2 <= y1) {
        out.x = 0; out.y = 0; out.w = 0; out.h = 0;
        return out;
    }
    out.x = x1; out.y = y1;
    out.w = x2 - x1;
    out.h = y2 - y1;
    return out;
}

static int rect_contains(const lume_layout_rect_t *r, int32_t x, int32_t y)
{
    return r->w > 0 && r->h > 0 &&
           x >= r->x && x < r->x + r->w &&
           y >= r->y && y < r->y + r->h;
}

void lume_hit_index_init(lume_hit_index_t *idx,
                         lume_hit_node_t *nodes, size_t capacity)
{
    if (!idx) return;
    idx->nodes = nodes;
    idx->capacity = capacity;
    idx->count = 0;
}

int lume_hit_index_build(lume_hit_index_t *idx,
                         const lume_layout_tree_t *tree,
                         const lume_layout_rect_t *rects, size_t count)
{
    size_t i;
    if (!idx || !idx->nodes || !tree || !tree->nodes || !rects) {
        return LUME_HIT_BAD_ARG;
    }
    if (count == 0 || count > idx->capacity || count > tree->capacity) {
        return LUME_HIT_BAD_CAP;
    }
    idx->count = count;
    /* K3 builds nodes in pre-order (parent before children, siblings in
     * order), so the array index IS depth-first paint order. Later siblings
     * and deeper children therefore paint later = nearer the viewer. */
    for (i = 0; i < count; i++) {
        const lume_layout_node_t *src = &tree->nodes[i];
        lume_hit_node_t *h = &idx->nodes[i];
        int32_t parent = src->parent;
        lume_layout_rect_t clip = rects[i];

        h->node_id = src->node_id;
        h->parent = parent;
        h->hit_flags = src->hit_flags;
        h->paint_order = (int32_t)i;
        h->scroll_dir = src->scroll_dir;
        h->scroll_range_v = src->scroll_range_v;
        h->scroll_range_h = src->scroll_range_h;
        if (i == 0) {
            h->bounds = rects[i];
            h->scroll_clip = rects[i];
        } else {
            if (parent >= 0 && (size_t)parent < count) {
                clip = rect_intersect(rects[i], idx->nodes[parent].bounds);
                h->scroll_clip = idx->nodes[parent].scroll_clip;
            } else {
                h->scroll_clip = clip;
            }
            h->bounds = clip;
        }
        /* A scrollable node clips every descendant to its own viewport. */
        if (h->hit_flags & LUME_HIT_F_SCROLLABLE) {
            h->scroll_clip = h->bounds;
        }
    }
    return 0;
}

int lume_hit_test(const lume_hit_index_t *idx, int32_t x, int32_t y)
{
    size_t i;
    if (!idx || !idx->nodes || idx->count == 0) return -1;
    /* Reverse paint order: topmost first, which is the deepest child for
     * overlapping parent/child bounds. */
    for (i = idx->count; i-- > 0;) {
        const lume_hit_node_t *h = &idx->nodes[i];
        if (!(h->hit_flags & LUME_HIT_F_CLICKABLE)) continue;
        if (!(h->hit_flags & LUME_HIT_F_VISIBLE)) continue;
        if (rect_contains(&h->bounds, x, y)) return (int)i;
    }
    return -1;
}

int lume_hit_resolve(const lume_hit_index_t *idx, int from, uint32_t want,
                     int *chain, size_t chain_cap, size_t *chain_len)
{
    int cur = from;
    size_t n = 0;
    if (!idx || !idx->nodes || from < 0 || (size_t)from >= idx->count) {
        if (chain_len) *chain_len = 0;
        return -1;
    }
    while (cur >= 0 && (size_t)cur < idx->count) {
        const lume_hit_node_t *h = &idx->nodes[cur];
        if (chain && n < chain_cap) chain[n] = cur;
        n++;
        if (h->hit_flags & want) {
            if (chain_len) *chain_len = n;
            return cur;
        }
        if (!(h->hit_flags & LUME_HIT_F_BUBBLE)) break;
        cur = h->parent;
    }
    if (chain_len) *chain_len = n;
    return -1;
}

int lume_hit_click_target(const lume_hit_index_t *idx, int hit)
{
    if (!idx || !idx->nodes || hit < 0 || (size_t)hit >= idx->count) return -1;
    /* press_cb drops bubbled CLICKED copies: only the exact hit node with a
     * registered press handler posts a click. */
    if (!(idx->nodes[hit].hit_flags & LUME_HIT_F_PRESS)) return -1;
    return hit;
}

static int find_scroll_owner(const lume_hit_index_t *idx, int from)
{
    int cur = from;
    while (cur >= 0 && (size_t)cur < idx->count) {
        const lume_hit_node_t *h = &idx->nodes[cur];
        if ((h->hit_flags & LUME_HIT_F_SCROLLABLE) &&
            (h->hit_flags & LUME_HIT_F_VISIBLE)) {
            if ((h->scroll_dir & LUME_HIT_DIR_VERT) && h->scroll_range_v > 0) {
                return cur;
            }
            if ((h->scroll_dir & LUME_HIT_DIR_HOR) && h->scroll_range_h > 0) {
                return cur;
            }
        }
        cur = h->parent;
    }
    return -1;
}

int lume_hit_pointer_down(lume_hit_pointer_t *p, const lume_hit_index_t *idx,
                          int32_t x, int32_t y)
{
    int hit, target;
    if (!p || !idx) return -1;
    p->active = 0;
    p->target = -1;
    p->scroll_owner = -1;
    p->scrolled = 0;
    hit = lume_hit_test(idx, x, y);
    if (hit < 0) return -1;
    target = lume_hit_resolve(idx, hit, LUME_HIT_F_GESTURE,
                              NULL, 0, NULL);
    if (target < 0) return -1;
    p->target = target;
    p->down_x = x;
    p->down_y = y;
    p->last_x = x;
    p->last_y = y;
    p->sum_x = 0;
    p->sum_y = 0;
    p->scroll_owner = find_scroll_owner(idx, hit);
    p->scroll_axes = 0;
    if (p->scroll_owner >= 0) {
        const lume_hit_node_t *s = &idx->nodes[p->scroll_owner];
        if ((s->scroll_dir & LUME_HIT_DIR_VERT) && s->scroll_range_v > 0) {
            p->scroll_axes |= LUME_HIT_DIR_VERT;
        }
        if ((s->scroll_dir & LUME_HIT_DIR_HOR) && s->scroll_range_h > 0) {
            p->scroll_axes |= LUME_HIT_DIR_HOR;
        }
    }
    p->active = 1;
    return target;
}

int lume_hit_pointer_move(lume_hit_pointer_t *p, const lume_hit_index_t *idx,
                          int32_t x, int32_t y,
                          int *out_kind, int *out_cancelled)
{
    if (out_kind) *out_kind = -1;
    if (out_cancelled) *out_cancelled = 0;
    if (!p || !idx || !p->active || p->target < 0) return -1;
    if (p->scrolled) {
        if (out_cancelled) *out_cancelled = 1;
        return p->target;
    }
    p->sum_x += x - p->last_x;
    p->sum_y += y - p->last_y;
    p->last_x = x;
    p->last_y = y;
    if (((p->scroll_axes & LUME_HIT_DIR_VERT) &&
         (p->sum_y > LUME_HIT_TAP_MOVE_PX || p->sum_y < -LUME_HIT_TAP_MOVE_PX)) ||
        ((p->scroll_axes & LUME_HIT_DIR_HOR) &&
         (p->sum_x > LUME_HIT_TAP_MOVE_PX || p->sum_x < -LUME_HIT_TAP_MOVE_PX))) {
        p->scrolled = 1;
        if (out_cancelled) *out_cancelled = 1;
        return p->target;
    }
    if (out_kind) *out_kind = LUME_HIT_EV_MOVE;
    return p->target;
}

int lume_hit_pointer_up(lume_hit_pointer_t *p, const lume_hit_index_t *idx,
                        int32_t x, int32_t y,
                        int *out_kind, int *out_cancelled)
{
    int target;
    (void)idx;
    (void)x;
    (void)y;
    if (out_kind) *out_kind = -1;
    if (out_cancelled) *out_cancelled = 0;
    if (!p || !p->active || p->target < 0) return -1;
    target = p->target;
    if (out_kind) *out_kind = LUME_HIT_EV_UP;
    if (out_cancelled) *out_cancelled = p->scrolled;
    p->active = 0;
    return target;
}
