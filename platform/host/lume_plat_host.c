#if !defined(_POSIX_C_SOURCE) && !defined(_WIN32)
#define _POSIX_C_SOURCE 200809L
#endif

#include "lume_plat_host.h"

#include <stdio.h>
#include <string.h>
#include <time.h>

static int64_t host_now_us(void *ctx)
{
    (void)ctx;
    struct timespec ts;
#if defined(CLOCK_MONOTONIC)
    if (clock_gettime(CLOCK_MONOTONIC, &ts) == 0) {
        return (int64_t)ts.tv_sec * 1000000LL + (int64_t)(ts.tv_nsec / 1000L);
    }
#endif
    if (timespec_get(&ts, TIME_UTC) == TIME_UTC) {
        return (int64_t)ts.tv_sec * 1000000LL + (int64_t)(ts.tv_nsec / 1000L);
    }
    return 0;
}

static void host_flush_rect(void *ctx, const uint16_t *pixels, int32_t stride,
                            int32_t x0, int32_t y0, int32_t x1, int32_t y1)
{
    lume_plat_host_t *h = (lume_plat_host_t *)ctx;
    if (h == NULL || pixels == NULL || stride <= 0) {
        return;
    }
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (h->width > 0 && x1 > h->width) x1 = h->width;
    if (h->height > 0 && y1 > h->height) y1 = h->height;
    if (x0 >= x1 || y0 >= y1) {
        return;
    }
    if (h->fb != NULL && h->stride > 0) {
        int32_t rw = x1 - x0;
        for (int32_t y = y0; y < y1; y++) {
            memcpy(h->fb + (size_t)y * (size_t)h->stride + (size_t)x0,
                   pixels + (size_t)y * (size_t)stride + (size_t)x0,
                   (size_t)rw * sizeof(uint16_t));
        }
    }
    h->flush_count++;
    h->flushed_pixels += (uint64_t)(x1 - x0) * (uint64_t)(y1 - y0);
    h->last_x0 = x0;
    h->last_y0 = y0;
    h->last_x1 = x1;
    h->last_y1 = y1;
}

static void host_log(void *ctx, lume_log_level_t level, const char *tag,
                     const char *fmt, va_list args)
{
    lume_plat_host_t *h = (lume_plat_host_t *)ctx;
    if (h != NULL && level > h->max_log_level) {
        return;
    }
    static const char *const k_lvl[] = {"E", "W", "I", "D"};
    const char *lstr = (level >= 0 && level <= LUME_LOG_DEBUG) ? k_lvl[level] : "?";
    fprintf(stderr, "[%s] %s: ", lstr, tag ? tag : "lume");
    vfprintf(stderr, fmt, args);
    fputc('\n', stderr);
}

void lume_plat_host_init(lume_plat_host_t *host, uint16_t *fb,
                         int32_t width, int32_t height, int32_t stride)
{
    if (host == NULL) {
        return;
    }
    memset(host, 0, sizeof(*host));
    host->fb = fb;
    host->width = width;
    host->height = height;
    host->stride = stride > 0 ? stride : width;
    host->max_log_level = LUME_LOG_INFO;

    lume_plat_ops_t ops = {
        .now_us = host_now_us,
        .flush_rect = host_flush_rect,
        .log = host_log,
        .ctx = host,
    };
    lume_plat_set_ops(&ops);
}

int lume_plat_host_write_ppm(const char *path, const uint16_t *rgb565,
                             int32_t width, int32_t height, int32_t stride)
{
    if (path == NULL || rgb565 == NULL || width <= 0 || height <= 0 || stride < width) {
        return -1;
    }
    FILE *fp = fopen(path, "wb");
    if (fp == NULL) {
        return -2;
    }
    if (fprintf(fp, "P6\n%d %d\n255\n", (int)width, (int)height) < 0) {
        fclose(fp);
        return -3;
    }
    for (int32_t y = 0; y < height; y++) {
        const uint16_t *row = rgb565 + (size_t)y * (size_t)stride;
        for (int32_t x = 0; x < width; x++) {
            uint16_t p = row[x];
            uint8_t r5 = (uint8_t)((p >> 11) & 0x1Fu);
            uint8_t g6 = (uint8_t)((p >> 5) & 0x3Fu);
            uint8_t b5 = (uint8_t)(p & 0x1Fu);
            uint8_t rgb[3] = {
                (uint8_t)((r5 << 3) | (r5 >> 2)),
                (uint8_t)((g6 << 2) | (g6 >> 4)),
                (uint8_t)((b5 << 3) | (b5 >> 2)),
            };
            if (fwrite(rgb, 1, 3, fp) != 3) {
                fclose(fp);
                return -4;
            }
        }
    }
    if (fclose(fp) != 0) {
        return -5;
    }
    return 0;
}
