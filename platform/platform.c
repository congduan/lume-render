#include "platform.h"

#include <string.h>

#if defined(__GNUC__) || defined(__clang__)
#define LUME_PLAT_WEAK __attribute__((weak))
#else
#define LUME_PLAT_WEAK
#endif

static lume_plat_ops_t s_plat_ops;

void lume_plat_set_ops(const lume_plat_ops_t *ops)
{
    if (ops != NULL) {
        s_plat_ops = *ops;
    } else {
        memset(&s_plat_ops, 0, sizeof(s_plat_ops));
    }
}

const lume_plat_ops_t *lume_plat_get_ops(void)
{
    return &s_plat_ops;
}

LUME_PLAT_WEAK int64_t lume_plat_now_us(void)
{
    if (s_plat_ops.now_us != NULL) {
        return s_plat_ops.now_us(s_plat_ops.ctx);
    }
    return 0;
}

LUME_PLAT_WEAK void lume_plat_flush_rect(const uint16_t *pixels, int32_t stride,
                                         int32_t x0, int32_t y0,
                                         int32_t x1, int32_t y1)
{
    if (s_plat_ops.flush_rect != NULL) {
        s_plat_ops.flush_rect(s_plat_ops.ctx, pixels, stride, x0, y0, x1, y1);
    }
}

LUME_PLAT_WEAK void lume_plat_log(lume_log_level_t level, const char *tag,
                                  const char *fmt, ...)
{
    if (s_plat_ops.log != NULL) {
        va_list args;
        va_start(args, fmt);
        s_plat_ops.log(s_plat_ops.ctx, level, tag, fmt, args);
        va_end(args);
    }
}
