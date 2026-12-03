/*
 * lume-render platform abstraction interface.
 *
 * The rendering core (include/lume/ + src/) has ZERO OS or MCU dependencies and
 * never includes this header or any platform SDK header. Applications and board
 * ports use this minimal 3-hook table to connect lume-render to a time source,
 * a display flush sink, and an optional logger.
 */
#ifndef LUME_PLATFORM_H
#define LUME_PLATFORM_H

#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    LUME_LOG_ERROR = 0,
    LUME_LOG_WARN  = 1,
    LUME_LOG_INFO  = 2,
    LUME_LOG_DEBUG = 3,
} lume_log_level_t;

/* Platform injection table. Any NULL callback falls back to a safe no-op (or 0
 * for now_us). */
typedef struct {
    /* Monotonic timestamp in microseconds. */
    int64_t (*now_us)(void *ctx);
    /* Submit an RGB565 rectangle [x0, x1) x [y0, y1) from `pixels` (row stride
     * in pixels). Coordinates use inclusive start, exclusive end. */
    void (*flush_rect)(void *ctx, const uint16_t *pixels, int32_t stride,
                       int32_t x0, int32_t y0, int32_t x1, int32_t y1);
    /* Diagnostic printf-style logger. */
    void (*log)(void *ctx, lume_log_level_t level, const char *tag,
                const char *fmt, va_list args);
    void *ctx;
} lume_plat_ops_t;

/* Register platform callbacks (struct is copied). Pass NULL to clear to no-op. */
void lume_plat_set_ops(const lume_plat_ops_t *ops);

/* Inspect the currently active platform ops table. */
const lume_plat_ops_t *lume_plat_get_ops(void);

/* Three platform injection entry points (dispatch through registered ops;
 * weakly defined on GCC/Clang so static ports may also override directly). */
int64_t lume_plat_now_us(void);
void lume_plat_flush_rect(const uint16_t *pixels, int32_t stride,
                          int32_t x0, int32_t y0, int32_t x1, int32_t y1);
void lume_plat_log(lume_log_level_t level, const char *tag,
                   const char *fmt, ...);

#ifdef __cplusplus
}
#endif

#endif /* LUME_PLATFORM_H */
