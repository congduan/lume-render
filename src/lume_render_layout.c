#include "lume_render_layout.h"
#include <limits.h>
#include <string.h>

static int32_t i32_max(int32_t a, int32_t b) { return a > b ? a : b; }

static int32_t clamp_dim(int32_t val, int32_t min_v, int32_t max_v, int has_max)
{
    int32_t hi = has_max ? max_v : INT32_MAX;
    /* Matches LVGL LV_CLAMP(min, val, max): LV_MAX(min, LV_MIN(val, max)). */
    if (val > hi) val = hi;
    if (val < min_v) val = min_v;
    return val;
}

static int32_t space_left(const lume_layout_node_t *n)
{
    return n->pad_left + n->border_width;
}
static int32_t space_right(const lume_layout_node_t *n)
{
    return n->pad_right + n->border_width;
}
static int32_t space_top(const lume_layout_node_t *n)
{
    return n->pad_top + n->border_width;
}
static int32_t space_bottom(const lume_layout_node_t *n)
{
    return n->pad_bottom + n->border_width;
}

static int is_flow_row(const lume_layout_node_t *n)
{
    return n->flex_flow == LUME_LAYOUT_FLOW_ROW ||
           n->flex_flow == LUME_LAYOUT_FLOW_ROW_WRAP;
}

static int is_flow_wrap(const lume_layout_node_t *n)
{
    return n->flex_flow == LUME_LAYOUT_FLOW_ROW_WRAP ||
           n->flex_flow == LUME_LAYOUT_FLOW_COLUMN_WRAP;
}

static int is_flex_item(const lume_layout_node_t *parent, const lume_layout_node_t *child)
{
    if (!parent || parent->display != LUME_DISPLAY_FLEX) return 0;
    if (child->flags & (LUME_LAYOUT_F_HIDDEN | LUME_LAYOUT_F_IGNORE_LAYOUT)) return 0;
    return 1;
}

static void effective_size_spec(const lume_layout_tree_t *t, int32_t idx, int horizontal,
                                lume_size_mode_t *mode_out, int32_t *val_out)
{
    const lume_layout_node_t *n = &t->nodes[idx];
    lume_size_mode_t mode = horizontal ? n->w_mode : n->h_mode;
    int32_t val = horizontal ? n->w_val : n->h_val;

    if (mode == LUME_SIZE_DEFAULT) {
        /* Bridge stretch semantics (lume_ui_bridge.c:271-280): cross-axis
         * stretch turns an unset cross dimension into 100%, preserving explicit
         * px/pct/auto sizes. */
        if (n->parent >= 0 && (size_t)n->parent < t->count) {
            const lume_layout_node_t *p = &t->nodes[n->parent];
            if (is_flex_item(p, n) && p->align_items == LUME_LAYOUT_CROSS_STRETCH) {
                int p_row = is_flow_row(p);
                if ((p_row && !horizontal) || (!p_row && horizontal)) {
                    *mode_out = LUME_SIZE_PCT;
                    *val_out = LUME_LAYOUT_PCT_SCALE;
                    return;
                }
            }
        }
        if (n->kind == LUME_LAYOUT_NODE_TEXT ||
            n->kind == LUME_LAYOUT_NODE_BUTTON ||
            n->kind == LUME_LAYOUT_NODE_IMAGE) {
            *mode_out = LUME_SIZE_CONTENT;
            *val_out = 0;
            return;
        }
        if (n->kind == LUME_LAYOUT_NODE_CANVAS) {
            *mode_out = LUME_SIZE_PX;
            *val_out = horizontal ? (val ? val : n->intrinsic_w)
                                  : (val ? val : n->intrinsic_h);
            return;
        }
        *mode_out = LUME_SIZE_PX;
        *val_out = LUME_LAYOUT_DEFAULT_PX;
        return;
    }

    *mode_out = mode;
    *val_out = val;
}

static void measure_self(const lume_layout_node_t *n, int32_t wrap_width,
                         int32_t *out_w, int32_t *out_h)
{
    int32_t sw = 0, sh = 0;
    if ((n->kind == LUME_LAYOUT_NODE_TEXT || n->kind == LUME_LAYOUT_NODE_BUTTON) && n->utf8) {
        const lume_font_t *font = n->font ? n->font : &lume_font_14;
        int32_t mw = wrap_width;
        if (n->flags & LUME_LAYOUT_F_HAS_MAX_W) {
            int32_t max_cw = n->max_w - space_left(n) - space_right(n);
            if (max_cw < 0) max_cw = 0;
            if (mw <= 0 || max_cw < mw) mw = max_cw;
        }
        lume_render_measure(font, n->utf8, mw, n->text_mode, &sw, &sh);
        if (n->flags & LUME_LAYOUT_F_HAS_MAX_H) {
            int32_t max_ch = n->max_h - space_top(n) - space_bottom(n);
            if (max_ch < 0) max_ch = 0;
            if (sh > max_ch) sh = max_ch;
        }
    } else if (n->kind == LUME_LAYOUT_NODE_IMAGE || n->kind == LUME_LAYOUT_NODE_CANVAS) {
        sw = n->intrinsic_w > 0 ? n->intrinsic_w : 0;
        sh = n->intrinsic_h > 0 ? n->intrinsic_h : 0;
    }
    if (out_w) *out_w = sw;
    if (out_h) *out_h = sh;
}

static int32_t resolve_translate(int32_t val, int is_pct, int32_t own_size)
{
    if (!is_pct) return val;
    return (int32_t)(((int64_t)own_size * (int64_t)val) / LUME_LAYOUT_PCT_SCALE);
}

/* Shift node `subroot` and all its descendants by (dx, dy) iteratively (O(1) stack). */
static void shift_subtree(lume_layout_tree_t *t, int32_t subroot, int32_t dx, int32_t dy)
{
    if (dx == 0 && dy == 0) return;
    int32_t cur = subroot;
    size_t limit = t->count * 2 + 2;
    size_t steps = 0;
    while (cur >= 0 && steps++ < limit) {
        t->rects[cur].x += dx;
        t->rects[cur].y += dy;
        int32_t fc = t->nodes[cur].first_child;
        if (fc >= 0 && (size_t)fc < t->count) {
            cur = fc;
        } else {
            while (cur >= 0 && cur != subroot) {
                int32_t ns = t->nodes[cur].next_sibling;
                if (ns >= 0 && (size_t)ns < t->count) {
                    cur = ns;
                    break;
                }
                cur = t->nodes[cur].parent;
            }
            if (cur == subroot) break;
        }
    }
}

/* Exact LVGL place_content (lv_flex.c:495-532). */
static void place_content(lume_layout_main_align_t place, int32_t max_size,
                          int32_t content_size, int32_t item_cnt,
                          int32_t *start_pos, int32_t *gap)
{
    if (item_cnt <= 1) {
        if (place == LUME_LAYOUT_ALIGN_SPACE_AROUND ||
            place == LUME_LAYOUT_ALIGN_SPACE_EVENLY) {
            place = LUME_LAYOUT_ALIGN_CENTER;
        }
    }
    switch (place) {
        case LUME_LAYOUT_ALIGN_CENTER:
            *gap = 0;
            *start_pos += (max_size - content_size) / 2;
            break;
        case LUME_LAYOUT_ALIGN_END:
            *gap = 0;
            *start_pos += max_size - content_size;
            break;
        case LUME_LAYOUT_ALIGN_SPACE_BETWEEN:
            *gap = (item_cnt > 1) ? ((max_size - content_size) / (item_cnt - 1)) : 0;
            break;
        case LUME_LAYOUT_ALIGN_SPACE_AROUND:
            *gap = (max_size - content_size) / item_cnt;
            *start_pos += *gap / 2;
            break;
        case LUME_LAYOUT_ALIGN_SPACE_EVENLY:
            *gap = (max_size - content_size) / (item_cnt + 1);
            *start_pos += *gap;
            break;
        default:
            *gap = 0;
            break;
    }
}

typedef struct {
    int32_t first_idx;
    int32_t end_idx; /* exclusive sibling index, or LUME_LAYOUT_NONE */
    int32_t track_cross_size;
    int32_t track_main_size;
    int32_t track_fix_main_size;
    int32_t item_cnt;
    int32_t grow_item_cnt;
} flex_track_t;

static int32_t child_main_with_margin(const lume_layout_tree_t *t, int32_t idx, int row)
{
    const lume_layout_node_t *n = &t->nodes[idx];
    const lume_layout_rect_t *r = &t->rects[idx];
    return row ? (n->margin_left + r->w + n->margin_right)
               : (n->margin_top + r->h + n->margin_bottom);
}

static int32_t child_cross_with_margin(const lume_layout_tree_t *t, int32_t idx, int row)
{
    const lume_layout_node_t *n = &t->nodes[idx];
    const lume_layout_rect_t *r = &t->rects[idx];
    return row ? (n->margin_top + r->h + n->margin_bottom)
               : (n->margin_left + r->w + n->margin_right);
}

/* Scan one track starting at sibling `start_idx`, mirroring lv_flex.c:233-330. */
static void find_track_end(lume_layout_tree_t *t, int32_t cont_idx, int32_t start_idx,
                           int row, int wrap, int32_t max_main_size, int32_t item_gap,
                           flex_track_t *tr)
{
    tr->first_idx = start_idx;
    tr->end_idx = LUME_LAYOUT_NONE;
    tr->track_cross_size = 0;
    tr->track_main_size = 0;
    tr->track_fix_main_size = 0;
    tr->item_cnt = 0;
    tr->grow_item_cnt = 0;

    int32_t grow_min_sum = 0;
    int first_eligible = 1;
    int32_t first_eligible_idx = LUME_LAYOUT_NONE;
    int32_t cur = start_idx;
    size_t limit = t->count + 1;
    size_t steps = 0;

    while (cur >= 0 && (size_t)cur < t->count && steps++ < limit) {
        const lume_layout_node_t *c = &t->nodes[cur];
        if (is_flex_item(&t->nodes[cont_idx], c)) {
            if (first_eligible_idx == LUME_LAYOUT_NONE) first_eligible_idx = cur;
            if (c->flex_grow > 0) {
                int32_t min_sz = row ? c->min_w : c->min_h;
                int32_t req = min_sz + (!first_eligible ? item_gap : 0);
                if (wrap && (tr->track_fix_main_size + grow_min_sum + req > max_main_size)) {
                    break;
                }
                grow_min_sum += req;
                if (!first_eligible) tr->track_fix_main_size += item_gap;
                tr->grow_item_cnt++;
            } else {
                int32_t sz = child_main_with_margin(t, cur, row);
                int32_t req = sz + (!first_eligible ? item_gap : 0);
                if (wrap && (tr->track_fix_main_size + grow_min_sum + req > max_main_size)) {
                    break;
                }
                tr->track_fix_main_size += req;
            }
            first_eligible = 0;
            int32_t cs = child_cross_with_margin(t, cur, row);
            if (cs > tr->track_cross_size) tr->track_cross_size = cs;
            tr->item_cnt++;
        }
        cur = c->next_sibling;
    }

    tr->track_main_size = tr->grow_item_cnt ? max_main_size : tr->track_fix_main_size;
    tr->end_idx = cur;

    /* Guarantee at least one eligible item per track (lv_flex.c:319-327). */
    if (cur >= 0 && tr->item_cnt == 0 && first_eligible_idx >= 0) {
        const lume_layout_node_t *c = &t->nodes[first_eligible_idx];
        tr->first_idx = first_eligible_idx;
        tr->end_idx = c->next_sibling;
        tr->item_cnt = 1;
        tr->track_cross_size = child_cross_with_margin(t, first_eligible_idx, row);
        if (c->flex_grow > 0) {
            tr->grow_item_cnt = 1;
            tr->track_fix_main_size = 0;
            tr->track_main_size = max_main_size;
        } else {
            tr->track_main_size = child_main_with_margin(t, first_eligible_idx, row);
            tr->track_fix_main_size = tr->track_main_size;
        }
    }
}

/* Position all flex items in a single track, mirroring lv_flex.c:335-490. */
static int position_track(lume_layout_tree_t *t, int32_t cont_idx, int row,
                          int32_t abs_x, int32_t abs_y, int32_t max_main_size,
                          int32_t item_gap, const flex_track_t *tr)
{
    const lume_layout_node_t *cont = &t->nodes[cont_idx];
    int changed = 0;

    /* Step 1: Grow distribution with min/max clamping (zero malloc). */
    if (tr->grow_item_cnt > 0) {
        int32_t cur = tr->first_idx;
        while (cur >= 0 && cur != tr->end_idx) {
            t->work[cur].grow_clamped = 0;
            t->work[cur].grow_final = 0;
            cur = t->nodes[cur].next_sibling;
        }

        int reiterate = 1;
        int guard = tr->grow_item_cnt + 2;
        while (reiterate && guard-- > 0) {
            reiterate = 0;
            int32_t grow_sum = 0;
            int32_t grow_max = tr->track_main_size - tr->track_fix_main_size;

            cur = tr->first_idx;
            while (cur >= 0 && cur != tr->end_idx) {
                const lume_layout_node_t *c = &t->nodes[cur];
                if (is_flex_item(cont, c) && c->flex_grow > 0) {
                    if (!t->work[cur].grow_clamped) grow_sum += (int32_t)c->flex_grow;
                    else grow_max -= t->work[cur].grow_final;
                }
                cur = c->next_sibling;
            }
            if (grow_sum <= 0) break;

            cur = tr->first_idx;
            while (cur >= 0 && cur != tr->end_idx) {
                const lume_layout_node_t *c = &t->nodes[cur];
                if (is_flex_item(cont, c) && c->flex_grow > 0 && !t->work[cur].grow_clamped) {
                    int32_t unit = grow_max / grow_sum;
                    int32_t sz = unit * (int32_t)c->flex_grow;
                    int32_t min_s = row ? c->min_w : c->min_h;
                    int32_t max_s = row ? c->max_w : c->max_h;
                    int has_max = row ? ((c->flags & LUME_LAYOUT_F_HAS_MAX_W) != 0)
                                      : ((c->flags & LUME_LAYOUT_F_HAS_MAX_H) != 0);
                    int32_t clamped = clamp_dim(sz, min_s, max_s, has_max);
                    if (clamped != sz) {
                        t->work[cur].grow_clamped = 1;
                        reiterate = 1;
                    }
                    t->work[cur].grow_final = clamped;
                    grow_sum -= (int32_t)c->flex_grow;
                    grow_max -= clamped;
                    if (grow_sum <= 0) break;
                }
                cur = c->next_sibling;
            }
        }
    }

    /* Step 2: Main-axis placement. */
    int32_t main_pos = 0;
    int32_t place_gap = 0;
    place_content(cont->justify_content, max_main_size, tr->track_main_size,
                  tr->item_cnt, &main_pos, &place_gap);

    /* Step 3: Cross-axis placement & final rect assignment. */
    lume_layout_cross_align_t cross_place =
        cont->align_items == LUME_LAYOUT_CROSS_STRETCH
            ? LUME_LAYOUT_CROSS_START : cont->align_items;

    int32_t cur = tr->first_idx;
    while (cur >= 0 && cur != tr->end_idx) {
        const lume_layout_node_t *c = &t->nodes[cur];
        if (!is_flex_item(cont, c)) {
            cur = c->next_sibling;
            continue;
        }

        if (c->flex_grow > 0) {
            int32_t s = t->work[cur].grow_final;
            if (row) {
                t->work[cur].w_layout = 1;
                t->work[cur].h_layout = 0;
                if (t->rects[cur].w != s) { t->rects[cur].w = s; changed = 1; }
            } else {
                t->work[cur].h_layout = 1;
                t->work[cur].w_layout = 0;
                if (t->rects[cur].h != s) { t->rects[cur].h = s; changed = 1; }
            }
        } else {
            t->work[cur].w_layout = 0;
            t->work[cur].h_layout = 0;
        }

        int32_t item_main = row ? t->rects[cur].w : t->rects[cur].h;
        int32_t item_cross = row ? t->rects[cur].h : t->rects[cur].w;
        int32_t m_main_start = row ? c->margin_left : c->margin_top;
        int32_t m_main_end = row ? c->margin_right : c->margin_bottom;
        int32_t m_cross_start = row ? c->margin_top : c->margin_left;
        int32_t m_cross_end = row ? c->margin_bottom : c->margin_right;

        int32_t cross_pos = 0;
        if (cross_place == LUME_LAYOUT_CROSS_CENTER) {
            /* Exact LVGL even-rounding (lv_flex.c:446-447). */
            cross_pos = (((tr->track_cross_size + 1) & (~1)) - item_cross) / 2;
            cross_pos += (m_cross_start - m_cross_end) / 2;
        } else if (cross_place == LUME_LAYOUT_CROSS_END) {
            cross_pos = tr->track_cross_size - item_cross - m_cross_end;
        } else {
            cross_pos = m_cross_start;
        }

        int32_t tr_x = resolve_translate(c->translate_x,
                                         (c->flags & LUME_LAYOUT_F_TR_X_PCT) != 0,
                                         t->rects[cur].w);
        int32_t tr_y = resolve_translate(c->translate_y,
                                         (c->flags & LUME_LAYOUT_F_TR_Y_PCT) != 0,
                                         t->rects[cur].h);

        int32_t nx = abs_x + tr_x + (row ? (main_pos + m_main_start) : cross_pos);
        int32_t ny = abs_y + tr_y + (row ? cross_pos : (main_pos + m_main_start));

        if (t->rects[cur].x != nx || t->rects[cur].y != ny) {
            t->rects[cur].x = nx;
            t->rects[cur].y = ny;
            changed = 1;
        }

        main_pos += item_main + item_gap + place_gap + m_main_start + m_main_end;
        cur = c->next_sibling;
    }

    return changed;
}

static int layout_flex_container(lume_layout_tree_t *t, int32_t cont_idx)
{
    const lume_layout_node_t *cont = &t->nodes[cont_idx];
    const lume_layout_rect_t *cr = &t->rects[cont_idx];

    int row = is_flow_row(cont);
    int wrap = is_flow_wrap(cont);

    lume_size_mode_t cw_mode, ch_mode;
    int32_t dummy;
    effective_size_spec(t, cont_idx, 1, &cw_mode, &dummy);
    effective_size_spec(t, cont_idx, 0, &ch_mode, &dummy);

    /* Can't wrap against an auto-sized main axis (lv_flex.c:240-242). */
    if (wrap && ((row && cw_mode == LUME_SIZE_CONTENT) ||
                 (!row && ch_mode == LUME_SIZE_CONTENT))) {
        wrap = 0;
    }

    int32_t item_gap = row ? cont->col_gap : cont->row_gap;
    int32_t track_gap = row ? cont->row_gap : cont->col_gap;

    int32_t content_w = cr->w - space_left(cont) - space_right(cont);
    int32_t content_h = cr->h - space_top(cont) - space_bottom(cont);
    int32_t max_main_size = row ? content_w : content_h;
    int32_t max_cross_size = row ? content_h : content_w;

    int32_t abs_x = cr->x + space_left(cont) - cont->scroll_x;
    int32_t abs_y = cr->y + space_top(cont) - cont->scroll_y;
    int32_t *cross_pos = row ? &abs_y : &abs_x;

    /* Bridge sets track_place = cross (STRETCH -> START), lume_ui_bridge.c:288-290. */
    lume_layout_main_align_t track_cross_place = LUME_LAYOUT_ALIGN_START;
    if (cont->align_items == LUME_LAYOUT_CROSS_CENTER)
        track_cross_place = LUME_LAYOUT_ALIGN_CENTER;
    else if (cont->align_items == LUME_LAYOUT_CROSS_END)
        track_cross_place = LUME_LAYOUT_ALIGN_END;

    /* Content-sized cross axis squeezes to START (lv_flex.c:158-161). */
    if ((row && ch_mode == LUME_SIZE_CONTENT && !t->work[cont_idx].h_layout) ||
        (!row && cw_mode == LUME_SIZE_CONTENT && !t->work[cont_idx].w_layout)) {
        track_cross_place = LUME_LAYOUT_ALIGN_START;
    }

    int32_t track_extra_gap = 0;
    if (track_cross_place != LUME_LAYOUT_ALIGN_START) {
        int32_t total_cross = 0;
        int32_t track_cnt = 0;
        int32_t start = cont->first_child;
        size_t guard = t->count + 1;
        while (start >= 0 && guard-- > 0) {
            flex_track_t tr;
            find_track_end(t, cont_idx, start, row, wrap, max_main_size, item_gap, &tr);
            if (tr.item_cnt == 0) break;
            total_cross += tr.track_cross_size + track_gap;
            track_cnt++;
            start = tr.end_idx;
        }
        if (track_cnt > 0) total_cross -= track_gap;
        place_content(track_cross_place, max_cross_size, total_cross, track_cnt,
                      cross_pos, &track_extra_gap);
    }

    int changed = 0;
    int32_t start = cont->first_child;
    size_t guard = t->count + 1;
    while (start >= 0 && guard-- > 0) {
        flex_track_t tr;
        find_track_end(t, cont_idx, start, row, wrap, max_main_size, item_gap, &tr);
        if (tr.item_cnt == 0) break;
        if (position_track(t, cont_idx, row, abs_x, abs_y, max_main_size, item_gap, &tr))
            changed = 1;
        *cross_pos += tr.track_cross_size + track_extra_gap + track_gap;
        start = tr.end_idx;
    }

    return changed;
}

/* Position a non-flex or IGNORE_LAYOUT child relative to parent (lv_obj_pos.c:613-694). */
static int position_non_flex_child(lume_layout_tree_t *t, int32_t idx)
{
    const lume_layout_node_t *n = &t->nodes[idx];
    if (n->flags & LUME_LAYOUT_F_HIDDEN) return 0;

    int32_t px = 0, py = 0, pw = 0, ph = 0;
    int32_t p_sl = 0, p_st = 0, p_sx = 0, p_sy = 0;
    if (n->parent >= 0 && (size_t)n->parent < t->count) {
        const lume_layout_node_t *p = &t->nodes[n->parent];
        const lume_layout_rect_t *pr = &t->rects[n->parent];
        px = pr->x; py = pr->y;
        p_sl = space_left(p); p_st = space_top(p);
        pw = pr->w - p_sl - space_right(p);
        ph = pr->h - p_st - space_bottom(p);
        p_sx = p->scroll_x; p_sy = p->scroll_y;
    }

    /* Anchored nodes with explicit target or OUT_* align are placed in the anchor pass. */
    if ((n->flags & LUME_LAYOUT_F_HAS_ALIGN) &&
        (n->align >= LUME_ANCHOR_OUT_TOP_LEFT ||
         (n->align_target >= 0 && n->align_target != idx))) {
        return 0;
    }

    int32_t w = t->rects[idx].w;
    int32_t h = t->rects[idx].h;
    int32_t x = (n->flags & LUME_LAYOUT_F_HAS_ALIGN) ? n->align_ofs_x : n->x;
    int32_t y = (n->flags & LUME_LAYOUT_F_HAS_ALIGN) ? n->align_ofs_y : n->y;

    x += resolve_translate(n->translate_x, (n->flags & LUME_LAYOUT_F_TR_X_PCT) != 0, w);
    y += resolve_translate(n->translate_y, (n->flags & LUME_LAYOUT_F_TR_Y_PCT) != 0, h);

    if (n->flags & LUME_LAYOUT_F_HAS_ALIGN) {
        switch (n->align) {
            case LUME_ANCHOR_TOP_LEFT: break;
            case LUME_ANCHOR_TOP_MID:      x += pw / 2 - w / 2; break;
            case LUME_ANCHOR_TOP_RIGHT:    x += pw - w; break;
            case LUME_ANCHOR_LEFT_MID:     y += ph / 2 - h / 2; break;
            case LUME_ANCHOR_BOTTOM_LEFT:  y += ph - h; break;
            case LUME_ANCHOR_BOTTOM_MID:   x += pw / 2 - w / 2; y += ph - h; break;
            case LUME_ANCHOR_BOTTOM_RIGHT: x += pw - w; y += ph - h; break;
            case LUME_ANCHOR_RIGHT_MID:    x += pw - w; y += ph / 2 - h / 2; break;
            case LUME_ANCHOR_CENTER:
            default:
                x += pw / 2 - w / 2;
                y += ph / 2 - h / 2;
                break;
        }
    }

    int32_t nx = px - p_sx + p_sl + x;
    int32_t ny = py - p_sy + p_st + y;
    if (t->rects[idx].x != nx || t->rects[idx].y != ny) {
        t->rects[idx].x = nx;
        t->rects[idx].y = ny;
        return 1;
    }
    return 0;
}

/* Position anchored node against base (lv_obj_align_to, lv_obj_pos.c:328-476). */
static int position_anchor(lume_layout_tree_t *t, int32_t idx)
{
    const lume_layout_node_t *n = &t->nodes[idx];
    if (n->flags & LUME_LAYOUT_F_HIDDEN) return 0;
    if (!(n->flags & LUME_LAYOUT_F_HAS_ALIGN)) return 0;
    if (n->parent >= 0 && (size_t)n->parent < t->count &&
        is_flex_item(&t->nodes[n->parent], n)) {
        return 0; /* In-flow flex child is controlled by parent flex layout */
    }

    int is_out = (n->align >= LUME_ANCHOR_OUT_TOP_LEFT);
    int32_t base_idx = n->align_target;
    if (base_idx < 0 || (size_t)base_idx >= t->count || base_idx == idx) {
        if (!is_out) return 0; /* Handled by position_non_flex_child */
        base_idx = n->parent;
    }
    if (base_idx < 0 || (size_t)base_idx >= t->count) return 0;

    const lume_layout_node_t *b = &t->nodes[base_idx];
    const lume_layout_rect_t *br = &t->rects[base_idx];
    int32_t bleft = space_left(b);
    int32_t btop = space_top(b);
    int32_t bcw = br->w - bleft - space_right(b);
    int32_t bch = br->h - btop - space_bottom(b);
    int32_t w = t->rects[idx].w;
    int32_t h = t->rects[idx].h;

    int32_t x = 0, y = 0;
    switch (n->align) {
        case LUME_ANCHOR_CENTER:
            x = bcw / 2 - w / 2 + bleft; y = bch / 2 - h / 2 + btop; break;
        case LUME_ANCHOR_TOP_LEFT:
            x = bleft; y = btop; break;
        case LUME_ANCHOR_TOP_MID:
            x = bcw / 2 - w / 2 + bleft; y = btop; break;
        case LUME_ANCHOR_TOP_RIGHT:
            x = bcw - w + bleft; y = btop; break;
        case LUME_ANCHOR_BOTTOM_LEFT:
            x = bleft; y = bch - h + btop; break;
        case LUME_ANCHOR_BOTTOM_MID:
            x = bcw / 2 - w / 2 + bleft; y = bch - h + btop; break;
        case LUME_ANCHOR_BOTTOM_RIGHT:
            x = bcw - w + bleft; y = bch - h + btop; break;
        case LUME_ANCHOR_LEFT_MID:
            x = bleft; y = bch / 2 - h / 2 + btop; break;
        case LUME_ANCHOR_RIGHT_MID:
            x = bcw - w + bleft; y = bch / 2 - h / 2 + btop; break;
        case LUME_ANCHOR_OUT_TOP_LEFT:
            x = 0; y = -h; break;
        case LUME_ANCHOR_OUT_TOP_MID:
            x = br->w / 2 - w / 2; y = -h; break;
        case LUME_ANCHOR_OUT_TOP_RIGHT:
            x = br->w - w; y = -h; break;
        case LUME_ANCHOR_OUT_BOTTOM_LEFT:
            x = 0; y = br->h; break;
        case LUME_ANCHOR_OUT_BOTTOM_MID:
            x = br->w / 2 - w / 2; y = br->h; break;
        case LUME_ANCHOR_OUT_BOTTOM_RIGHT:
            x = br->w - w; y = br->h; break;
        case LUME_ANCHOR_OUT_LEFT_TOP:
            x = -w; y = 0; break;
        case LUME_ANCHOR_OUT_LEFT_MID:
            x = -w; y = br->h / 2 - h / 2; break;
        case LUME_ANCHOR_OUT_LEFT_BOTTOM:
            x = -w; y = br->h - h; break;
        case LUME_ANCHOR_OUT_RIGHT_TOP:
            x = br->w; y = 0; break;
        case LUME_ANCHOR_OUT_RIGHT_MID:
            x = br->w; y = br->h / 2 - h / 2; break;
        case LUME_ANCHOR_OUT_RIGHT_BOTTOM:
            x = br->w; y = br->h - h; break;
        default:
            break;
    }

    int32_t tr_x = resolve_translate(n->translate_x, (n->flags & LUME_LAYOUT_F_TR_X_PCT) != 0, w);
    int32_t tr_y = resolve_translate(n->translate_y, (n->flags & LUME_LAYOUT_F_TR_Y_PCT) != 0, h);
    int32_t nx = br->x + x + n->align_ofs_x + tr_x;
    int32_t ny = br->y + y + n->align_ofs_y + tr_y;

    int32_t dx = nx - t->rects[idx].x;
    int32_t dy = ny - t->rects[idx].y;
    if (dx != 0 || dy != 0) {
        shift_subtree(t, idx, dx, dy);
        return 1;
    }
    return 0;
}

/* Resolve node's own width and height in top-down pass (lv_obj_pos.c:87-160). */
static int resolve_node_size(lume_layout_tree_t *t, int32_t idx, int iter)
{
    const lume_layout_node_t *n = &t->nodes[idx];
    if (n->flags & LUME_LAYOUT_F_HIDDEN) {
        lume_layout_rect_t zero = {0, 0, 0, 0};
        if (memcmp(&t->rects[idx], &zero, sizeof(zero)) != 0) {
            t->rects[idx] = zero;
            return 1;
        }
        return 0;
    }

    int changed = 0;
    int32_t sl = space_left(n), sr = space_right(n);
    int32_t st = space_top(n), sb = space_bottom(n);

    lume_size_mode_t w_mode, h_mode;
    int32_t w_val, h_val;
    effective_size_spec(t, idx, 1, &w_mode, &w_val);
    effective_size_spec(t, idx, 0, &h_mode, &h_val);

    int32_t w = t->rects[idx].w;
    if (!t->work[idx].w_layout) {
        if (w_mode == LUME_SIZE_PX) {
            w = w_val;
        } else if (w_mode == LUME_SIZE_PCT) {
            if (n->parent < 0 || (size_t)n->parent >= t->count) {
                w = sl + sr;
            } else {
                lume_size_mode_t pw_mode;
                int32_t dummy;
                effective_size_spec(t, n->parent, 1, &pw_mode, &dummy);
                if (!t->work[n->parent].w_layout && pw_mode == LUME_SIZE_CONTENT) {
                    /* LVGL cycle breaking (lv_obj_pos.c:116-118). */
                    w = sl + sr;
                } else {
                    const lume_layout_node_t *p = &t->nodes[n->parent];
                    int32_t parent_cw = t->rects[n->parent].w - space_left(p) - space_right(p);
                    w = (int32_t)(((int64_t)w_val * (int64_t)parent_cw) / LUME_LAYOUT_PCT_SCALE);
                    w -= n->margin_left + n->margin_right;
                }
            }
        } else { /* LUME_SIZE_CONTENT */
            int32_t sw = 0;
            measure_self(n, 0, &sw, NULL);
            int32_t self_w = sw + sl + sr;
            w = (iter == 0 || n->first_child < 0) ? self_w : i32_max(t->rects[idx].w, self_w);
        }
        w = clamp_dim(w, n->min_w, n->max_w, (n->flags & LUME_LAYOUT_F_HAS_MAX_W) != 0);
        if (t->rects[idx].w != w) { t->rects[idx].w = w; changed = 1; }
    }

    int32_t h = t->rects[idx].h;
    if (!t->work[idx].h_layout) {
        if (h_mode == LUME_SIZE_PX) {
            h = h_val;
        } else if (h_mode == LUME_SIZE_PCT) {
            if (n->parent < 0 || (size_t)n->parent >= t->count) {
                h = st + sb;
            } else {
                lume_size_mode_t ph_mode;
                int32_t dummy;
                effective_size_spec(t, n->parent, 0, &ph_mode, &dummy);
                if (!t->work[n->parent].h_layout && ph_mode == LUME_SIZE_CONTENT) {
                    /* LVGL cycle breaking (lv_obj_pos.c:148-150). */
                    h = st + sb;
                } else {
                    const lume_layout_node_t *p = &t->nodes[n->parent];
                    int32_t parent_ch = t->rects[n->parent].h - space_top(p) - space_bottom(p);
                    h = (int32_t)(((int64_t)h_val * (int64_t)parent_ch) / LUME_LAYOUT_PCT_SCALE);
                    h -= n->margin_top + n->margin_bottom;
                }
            }
        } else { /* LUME_SIZE_CONTENT */
            int32_t wrap_w = 0;
            if (w_mode != LUME_SIZE_CONTENT || t->work[idx].w_layout) {
                wrap_w = w - sl - sr;
                if (wrap_w < 0) wrap_w = 0;
            }
            int32_t sh = 0;
            measure_self(n, wrap_w, NULL, &sh);
            int32_t self_h = sh + st + sb;
            h = (iter == 0 || n->first_child < 0) ? self_h : i32_max(t->rects[idx].h, self_h);
        }
        h = clamp_dim(h, n->min_h, n->max_h, (n->flags & LUME_LAYOUT_F_HAS_MAX_H) != 0);
        if (t->rects[idx].h != h) { t->rects[idx].h = h; changed = 1; }
    }

    return changed;
}

/* Bottom-up content size calculation (lv_obj_pos.c:1077-1222). */
static int update_content_size(lume_layout_tree_t *t, int32_t idx)
{
    const lume_layout_node_t *n = &t->nodes[idx];
    if (n->flags & LUME_LAYOUT_F_HIDDEN) return 0;

    lume_size_mode_t w_mode, h_mode;
    int32_t dummy;
    effective_size_spec(t, idx, 1, &w_mode, &dummy);
    effective_size_spec(t, idx, 0, &h_mode, &dummy);

    int need_w = (w_mode == LUME_SIZE_CONTENT && !t->work[idx].w_layout);
    int need_h = (h_mode == LUME_SIZE_CONTENT && !t->work[idx].h_layout);
    if (!need_w && !need_h) return 0;

    int32_t sl = space_left(n), sr = space_right(n);
    int32_t st = space_top(n), sb = space_bottom(n);
    int changed = 0;

    if (need_w) {
        int32_t sw = 0;
        measure_self(n, 0, &sw, NULL);
        int32_t self_w = sw + sl + sr;
        int32_t child_res = INT32_MIN;

        int32_t c = n->first_child;
        size_t guard = t->count + 1;
        while (c >= 0 && (size_t)c < t->count && guard-- > 0) {
            const lume_layout_node_t *cn = &t->nodes[c];
            if (!(cn->flags & LUME_LAYOUT_F_HIDDEN)) {
                int32_t tmp = INT32_MIN;
                if (is_flex_item(n, cn)) {
                    tmp = (t->rects[c].x + t->rects[c].w) - t->rects[idx].x;
                } else {
                    int left_aligned = !(cn->flags & LUME_LAYOUT_F_HAS_ALIGN) ||
                        cn->align == LUME_ANCHOR_TOP_LEFT ||
                        cn->align == LUME_ANCHOR_BOTTOM_LEFT ||
                        cn->align == LUME_ANCHOR_LEFT_MID;
                    if (left_aligned) {
                        tmp = (t->rects[c].x + t->rects[c].w) - t->rects[idx].x;
                    } else if (cn->align_ofs_x == 0) {
                        tmp = t->rects[c].w + sl + cn->margin_right;
                    }
                }
                if (tmp != INT32_MIN) {
                    child_res = i32_max(child_res, tmp + cn->margin_right);
                }
            }
            c = cn->next_sibling;
        }
        int32_t w = (child_res == INT32_MIN) ? self_w : i32_max(self_w, child_res + sr);
        w = clamp_dim(w, n->min_w, n->max_w, (n->flags & LUME_LAYOUT_F_HAS_MAX_W) != 0);
        if (t->rects[idx].w != w) { t->rects[idx].w = w; changed = 1; }
    }

    if (need_h) {
        int32_t wrap_w = 0;
        if (w_mode != LUME_SIZE_CONTENT || t->work[idx].w_layout) {
            wrap_w = t->rects[idx].w - sl - sr;
            if (wrap_w < 0) wrap_w = 0;
        }
        int32_t sh = 0;
        measure_self(n, wrap_w, NULL, &sh);
        int32_t self_h = sh + st + sb;
        int32_t child_res = INT32_MIN;

        int32_t c = n->first_child;
        size_t guard = t->count + 1;
        while (c >= 0 && (size_t)c < t->count && guard-- > 0) {
            const lume_layout_node_t *cn = &t->nodes[c];
            if (!(cn->flags & LUME_LAYOUT_F_HIDDEN)) {
                int32_t tmp = INT32_MIN;
                if (is_flex_item(n, cn)) {
                    tmp = (t->rects[c].y + t->rects[c].h) - t->rects[idx].y;
                } else {
                    int top_aligned = !(cn->flags & LUME_LAYOUT_F_HAS_ALIGN) ||
                        cn->align == LUME_ANCHOR_TOP_LEFT ||
                        cn->align == LUME_ANCHOR_TOP_MID ||
                        cn->align == LUME_ANCHOR_TOP_RIGHT;
                    if (top_aligned) {
                        tmp = (t->rects[c].y + t->rects[c].h) - t->rects[idx].y;
                    } else if (cn->align_ofs_y == 0) {
                        tmp = t->rects[c].h + st + cn->margin_top;
                    }
                }
                if (tmp != INT32_MIN) {
                    child_res = i32_max(child_res, tmp + cn->margin_bottom);
                }
            }
            c = cn->next_sibling;
        }
        int32_t h = (child_res == INT32_MIN) ? self_h : i32_max(self_h, child_res + sb);
        h = clamp_dim(h, n->min_h, n->max_h, (n->flags & LUME_LAYOUT_F_HAS_MAX_H) != 0);
        if (t->rects[idx].h != h) { t->rects[idx].h = h; changed = 1; }
    }

    return changed;
}

void lume_layout_node_init(lume_layout_node_t *node)
{
    if (!node) return;
    memset(node, 0, sizeof(*node));
    node->parent = LUME_LAYOUT_NONE;
    node->first_child = LUME_LAYOUT_NONE;
    node->next_sibling = LUME_LAYOUT_NONE;
    /* K4 retained hit state: no wire id / no eligibility until the bridge
     * wiring or the hit-index builder fills these in. */
    node->node_id = LUME_LAYOUT_NONE;
    node->hit_flags = 0;
    node->paint_order = -1;
    node->scroll_clip.x = 0;
    node->scroll_clip.y = 0;
    node->scroll_clip.w = 0;
    node->scroll_clip.h = 0;
    node->hit_bounds.x = 0;
    node->hit_bounds.y = 0;
    node->hit_bounds.w = 0;
    node->hit_bounds.h = 0;
    node->scroll_dir = 0;
    node->scroll_range_v = 0;
    node->scroll_range_h = 0;
    node->align = LUME_ANCHOR_NONE;
    node->align_target = LUME_LAYOUT_NONE;
}

void lume_layout_tree_init(lume_layout_tree_t *tree,
                           lume_layout_node_t *nodes,
                           lume_layout_rect_t *rects,
                           lume_layout_work_t *work,
                           size_t capacity)
{
    if (!tree) return;
    tree->nodes = nodes;
    tree->rects = rects;
    tree->work = work;
    tree->count = 0;
    tree->capacity = capacity;
    tree->root = LUME_LAYOUT_NONE;
}

int32_t lume_layout_tree_add(lume_layout_tree_t *tree, int32_t parent,
                             const lume_layout_node_t *node)
{
    if (!tree || !tree->nodes || !node || tree->count >= tree->capacity) return -1;
    if (parent != LUME_LAYOUT_NONE && (parent < 0 || (size_t)parent >= tree->count))
        return -1;
    int32_t idx = (int32_t)tree->count++;
    tree->nodes[idx] = *node;
    tree->nodes[idx].parent = parent;
    tree->nodes[idx].first_child = LUME_LAYOUT_NONE;
    tree->nodes[idx].next_sibling = LUME_LAYOUT_NONE;
    if (parent == LUME_LAYOUT_NONE) {
        if (tree->root == LUME_LAYOUT_NONE) tree->root = idx;
    } else {
        int32_t c = tree->nodes[parent].first_child;
        if (c == LUME_LAYOUT_NONE) {
            tree->nodes[parent].first_child = idx;
        } else {
            size_t guard = tree->count;
            while (tree->nodes[c].next_sibling != LUME_LAYOUT_NONE && guard-- > 0) {
                c = tree->nodes[c].next_sibling;
            }
            tree->nodes[c].next_sibling = idx;
        }
    }
    return idx;
}

/* Rebuild first_child/next_sibling links from node->parent (supports reparented trees). */
int lume_layout_tree_link(lume_layout_tree_t *tree)
{
    if (!tree || !tree->nodes) return -1;
    for (size_t i = 0; i < tree->count; i++) {
        tree->nodes[i].first_child = LUME_LAYOUT_NONE;
        tree->nodes[i].next_sibling = LUME_LAYOUT_NONE;
    }
    tree->root = LUME_LAYOUT_NONE;
    for (size_t i = 0; i < tree->count; i++) {
        int32_t p = tree->nodes[i].parent;
        if (p == LUME_LAYOUT_NONE) {
            if (tree->root == LUME_LAYOUT_NONE) tree->root = (int32_t)i;
        } else if (p >= 0 && (size_t)p < tree->count && p != (int32_t)i) {
            int32_t c = tree->nodes[p].first_child;
            if (c == LUME_LAYOUT_NONE) {
                tree->nodes[p].first_child = (int32_t)i;
            } else {
                size_t guard = tree->count;
                while (tree->nodes[c].next_sibling != LUME_LAYOUT_NONE && guard-- > 0) {
                    c = tree->nodes[c].next_sibling;
                }
                tree->nodes[c].next_sibling = (int32_t)i;
            }
        } else {
            return -2;
        }
    }
    return tree->count == 0 || tree->root != LUME_LAYOUT_NONE ? 0 : -3;
}

int lume_render_layout(lume_layout_tree_t *tree, lume_layout_stats_t *stats)
{
    lume_layout_stats_t st = {0, 0, 0};
    if (!tree || !tree->nodes || !tree->rects || !tree->work) {
        st.error = -1;
        if (stats) *stats = st;
        return -1;
    }
    if (tree->count == 0) {
        st.converged = 1;
        if (stats) *stats = st;
        return 0;
    }
    if (tree->root < 0 || (size_t)tree->root >= tree->count) {
        st.error = -2;
        if (stats) *stats = st;
        return -2;
    }

    memset(tree->rects, 0, tree->count * sizeof(tree->rects[0]));
    memset(tree->work, 0, tree->count * sizeof(tree->work[0]));

    /* Root origin is fixed at its x, y (typically 0, 0). */
    tree->rects[tree->root].x = tree->nodes[tree->root].x;
    tree->rects[tree->root].y = tree->nodes[tree->root].y;

    size_t step_limit = tree->count * 2 + 2;

    for (int iter = 0; iter < LUME_LAYOUT_MAX_ITERS; iter++) {
        int changed = 0;
        st.iterations = iter + 1;

        /* Pass A: Iterative pre-order size resolution (top-down). */
        {
            int32_t cur = tree->root;
            size_t steps = 0;
            while (cur >= 0 && steps++ < step_limit) {
                if (resolve_node_size(tree, cur, iter)) changed = 1;
                int32_t fc = (tree->nodes[cur].flags & LUME_LAYOUT_F_HIDDEN)
                                 ? LUME_LAYOUT_NONE : tree->nodes[cur].first_child;
                if (fc >= 0 && (size_t)fc < tree->count) {
                    cur = fc;
                } else {
                    while (cur >= 0 && cur != tree->root) {
                        int32_t ns = tree->nodes[cur].next_sibling;
                        if (ns >= 0 && (size_t)ns < tree->count) { cur = ns; break; }
                        cur = tree->nodes[cur].parent;
                    }
                    if (cur == tree->root) break;
                }
            }
        }

        /* Pass B: Iterative pre-order flex & non-flex positioning (top-down). */
        {
            int32_t cur = tree->root;
            size_t steps = 0;
            while (cur >= 0 && steps++ < step_limit) {
                const lume_layout_node_t *n = &tree->nodes[cur];
                if (!(n->flags & LUME_LAYOUT_F_HIDDEN)) {
                    if (cur != tree->root) {
                        const lume_layout_node_t *p = &tree->nodes[n->parent];
                        if (!is_flex_item(p, n)) {
                            if (position_non_flex_child(tree, cur)) changed = 1;
                        }
                    }
                    if (n->display == LUME_DISPLAY_FLEX && n->first_child >= 0) {
                        if (layout_flex_container(tree, cur)) changed = 1;
                    }
                }
                int32_t fc = (n->flags & LUME_LAYOUT_F_HIDDEN)
                                 ? LUME_LAYOUT_NONE : n->first_child;
                if (fc >= 0 && (size_t)fc < tree->count) {
                    cur = fc;
                } else {
                    while (cur >= 0 && cur != tree->root) {
                        int32_t ns = tree->nodes[cur].next_sibling;
                        if (ns >= 0 && (size_t)ns < tree->count) { cur = ns; break; }
                        cur = tree->nodes[cur].parent;
                    }
                    if (cur == tree->root) break;
                }
            }
        }

        /* Pass C: Iterative post-order content sizing (bottom-up). */
        {
            int32_t cur = tree->root;
            int32_t prev = LUME_LAYOUT_NONE;
            size_t steps = 0;
            while (cur >= 0 && steps++ < step_limit) {
                int32_t parent = tree->nodes[cur].parent;
                if (prev == parent) {
                    int32_t fc = (tree->nodes[cur].flags & LUME_LAYOUT_F_HIDDEN)
                                     ? LUME_LAYOUT_NONE : tree->nodes[cur].first_child;
                    if (fc >= 0 && (size_t)fc < tree->count) {
                        prev = cur;
                        cur = fc;
                        continue;
                    }
                } else if (prev >= 0 && (size_t)prev < tree->count) {
                    int32_t ns = tree->nodes[prev].next_sibling;
                    if (ns >= 0 && (size_t)ns < tree->count) {
                        prev = cur;
                        cur = ns;
                        continue;
                    }
                }
                if (update_content_size(tree, cur)) changed = 1;
                if (cur == tree->root) break;
                prev = cur;
                cur = parent;
            }
        }

        /* Pass D: Iterative pre-order anchor alignment (align_to / OUT_*). */
        {
            int32_t cur = tree->root;
            size_t steps = 0;
            while (cur >= 0 && steps++ < step_limit) {
                if (cur != tree->root && !(tree->nodes[cur].flags & LUME_LAYOUT_F_HIDDEN)) {
                    if (position_anchor(tree, cur)) changed = 1;
                }
                int32_t fc = (tree->nodes[cur].flags & LUME_LAYOUT_F_HIDDEN)
                                 ? LUME_LAYOUT_NONE : tree->nodes[cur].first_child;
                if (fc >= 0 && (size_t)fc < tree->count) {
                    cur = fc;
                } else {
                    while (cur >= 0 && cur != tree->root) {
                        int32_t ns = tree->nodes[cur].next_sibling;
                        if (ns >= 0 && (size_t)ns < tree->count) { cur = ns; break; }
                        cur = tree->nodes[cur].parent;
                    }
                    if (cur == tree->root) break;
                }
            }
        }

        if (!changed) {
            st.converged = 1;
            break;
        }
    }

    if (stats) *stats = st;
    return 0;
}
