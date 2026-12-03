/*
 * Host platform port for lume-render (libc monotonic clock, stderr logging,
 * optional RGB565 backing surface capture, and binary PPM export).
 */
#ifndef LUME_PLAT_HOST_H
#define LUME_PLAT_HOST_H

#include "platform.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    /* Optional destination framebuffer copied into by flush_rect. */
    uint16_t *fb;
    int32_t width;
    int32_t height;
    int32_t stride;
    /* Counters updated on each flush_rect call. */
    uint32_t flush_count;
    uint64_t flushed_pixels;
    int32_t last_x0, last_y0, last_x1, last_y1;
    /* Minimum log level printed to stderr (default LUME_LOG_INFO). */
    lume_log_level_t max_log_level;
} lume_plat_host_t;

/* Populate a host context and register it via lume_plat_set_ops().
 * `fb` may be NULL if only flush accounting / time / logging are needed. */
void lume_plat_host_init(lume_plat_host_t *host, uint16_t *fb,
                         int32_t width, int32_t height, int32_t stride);

/* Export an RGB565 framebuffer to a binary P6 PPM image. Returns 0 on success,
 * negative errno-style code on failure. */
int lume_plat_host_write_ppm(const char *path, const uint16_t *rgb565,
                             int32_t width, int32_t height, int32_t stride);

#ifdef __cplusplus
}
#endif

#endif /* LUME_PLAT_HOST_H */
