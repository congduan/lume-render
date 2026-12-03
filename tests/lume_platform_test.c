/* Host unit test for platform/platform.h and platform/host/lume_plat_host.c. */
#include "lume/render.h"
#include "lume_plat_host.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

#define W 32
#define H 24

static uint16_t s_src[W * H];
static uint16_t s_dst[W * H];

static int64_t fake_now(void *ctx)
{
    int64_t *v = (int64_t *)ctx;
    *v += 1000;
    return *v;
}

int main(void)
{
    /* Default (cleared) ops are safe no-ops. */
    lume_plat_set_ops(NULL);
    assert(lume_plat_now_us() == 0);
    lume_plat_flush_rect(s_src, W, 0, 0, W, H);
    lume_plat_log(LUME_LOG_INFO, "test", "ignored when unset");

    /* Host port binds monotonic clock, framebuffer flush, and stderr log. */
    lume_plat_host_t host;
    lume_plat_host_init(&host, s_dst, W, H, W);
    host.max_log_level = LUME_LOG_WARN; /* keep stdout/stderr quiet on PASS */

    int64_t t0 = lume_plat_now_us();
    int64_t t1 = lume_plat_now_us();
    assert(t0 > 0 && t1 >= t0);

    memset(s_src, 0, sizeof(s_src));
    memset(s_dst, 0, sizeof(s_dst));
    lume_draw_cmd_t cmds[4];
    lume_draw_list_t list;
    lume_render_init(&list, cmds, 4);
    assert(lume_render_push(&list, (lume_draw_cmd_t){
        .kind = LUME_DRAW_RECT, .x = 4, .y = 6, .w = 12, .h = 10, .color = 0xF800u,
    }) == 0);
    lume_render_execute(&list, s_src, W, H, W);

    /* Flush only the dirty rect through the platform hook. */
    lume_plat_flush_rect(s_src, W, list.dirty.x0, list.dirty.y0,
                         list.dirty.x1, list.dirty.y1);
    assert(host.flush_count == 1u);
    assert(host.flushed_pixels == 12u * 10u);
    assert(host.last_x0 == 4 && host.last_y0 == 6 &&
           host.last_x1 == 16 && host.last_y1 == 16);
    assert(memcmp(s_src, s_dst, sizeof(s_src)) == 0);

    /* Custom ops override works cleanly. */
    int64_t counter = 42000;
    lume_plat_ops_t custom = {
        .now_us = fake_now,
        .flush_rect = NULL,
        .log = NULL,
        .ctx = &counter,
    };
    lume_plat_set_ops(&custom);
    assert(lume_plat_now_us() == 43000);
    assert(lume_plat_now_us() == 44000);
    lume_plat_set_ops(NULL);

    printf("PASS lume_platform: default no-op, host clock/flush/clip, custom ops override\n");
    return 0;
}
