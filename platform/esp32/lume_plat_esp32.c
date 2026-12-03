/*
 * ESP32-S3 QSPI async DMA ring-buffer reference port for lume-render.
 * Compiled only under ESP-IDF (ESP_PLATFORM).
 */
#include "lume_plat_esp32.h"

#ifdef ESP_PLATFORM

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define LCD_CMD_CASET  0x2Au
#define LCD_CMD_RASET  0x2Bu
#define LCD_CMD_RAMWR  0x2Cu
#define LCD_CMD_RAMWRC 0x3Cu

static inline void copy_swap_rgb565(uint16_t *dst, const uint16_t *src, size_t count)
{
    if ((((uintptr_t)dst | (uintptr_t)src) & 3u) == 0u) {
        size_t pairs = count >> 1;
        uint32_t *d32 = (uint32_t *)dst;
        const uint32_t *s32 = (const uint32_t *)src;
        for (size_t i = 0; i < pairs; i++) {
            uint32_t v = s32[i];
            d32[i] = ((v & 0x00FF00FFu) << 8) | ((v >> 8) & 0x00FF00FFu);
        }
        if (count & 1u) {
            uint16_t v = src[count - 1];
            dst[count - 1] = (uint16_t)((v << 8) | (v >> 8));
        }
        return;
    }
    for (size_t i = 0; i < count; i++) {
        uint16_t v = src[i];
        dst[i] = (uint16_t)((v << 8) | (v >> 8));
    }
}

static int recycle_oldest_slot(lume_plat_esp32_t *p, TickType_t wait_ticks)
{
    if (p->ring_used == 0u) {
        return 0;
    }
    lume_plat_esp32_slot_t *slot = &p->ring[p->ring_head];
    while (slot->tx_rem > 0u) {
        spi_transaction_t *done = NULL;
        esp_err_t err = spi_device_get_trans_result(p->cfg.spi_dev, &done, wait_ticks);
        if (err != ESP_OK) {
            return 0;
        }
        slot->tx_rem--;
    }
    p->ring_head = (uint8_t)((p->ring_head + 1u) % p->ring_count);
    p->ring_used--;
    return 1;
}

static lume_plat_esp32_slot_t *acquire_ring_slot(lume_plat_esp32_t *p)
{
    while (p->ring_used > 0u && recycle_oldest_slot(p, 0)) {}
    if (p->ring_used >= p->ring_count) {
        (void)recycle_oldest_slot(p, portMAX_DELAY);
    }
    return &p->ring[p->ring_tail];
}

static esp_err_t submit_ring_slot(lume_plat_esp32_t *p,
                                  lume_plat_esp32_slot_t *slot,
                                  size_t count,
                                  int32_t x0, int32_t x1,
                                  int32_t win_y0, int32_t win_y1,
                                  int is_first_slice)
{
    esp_err_t err = ESP_OK;
    uint8_t queued = 0u;

    if (is_first_slice) {
        int32_t px1 = x0 + p->cfg.col_offset;
        int32_t px2 = x1 - 1 + p->cfg.col_offset;
        int32_t py1 = win_y0;
        int32_t py2 = win_y1 - 1;

        memset(&slot->caset_tx, 0, sizeof(slot->caset_tx));
        slot->caset_tx.cmd = p->cfg.qspi_op_cmd;
        slot->caset_tx.addr = ((uint32_t)LCD_CMD_CASET << 8);
        slot->caset_tx.length = 32u;
        slot->caset_tx.flags = SPI_TRANS_USE_TXDATA;
        slot->caset_tx.tx_data[0] = (uint8_t)(px1 >> 8);
        slot->caset_tx.tx_data[1] = (uint8_t)px1;
        slot->caset_tx.tx_data[2] = (uint8_t)(px2 >> 8);
        slot->caset_tx.tx_data[3] = (uint8_t)px2;
        err = spi_device_queue_trans(p->cfg.spi_dev, &slot->caset_tx, portMAX_DELAY);
        if (err == ESP_OK) queued++;

        if (err == ESP_OK) {
            memset(&slot->raset_tx, 0, sizeof(slot->raset_tx));
            slot->raset_tx.cmd = p->cfg.qspi_op_cmd;
            slot->raset_tx.addr = ((uint32_t)LCD_CMD_RASET << 8);
            slot->raset_tx.length = 32u;
            slot->raset_tx.flags = SPI_TRANS_USE_TXDATA;
            slot->raset_tx.tx_data[0] = (uint8_t)(py1 >> 8);
            slot->raset_tx.tx_data[1] = (uint8_t)py1;
            slot->raset_tx.tx_data[2] = (uint8_t)(py2 >> 8);
            slot->raset_tx.tx_data[3] = (uint8_t)py2;
            err = spi_device_queue_trans(p->cfg.spi_dev, &slot->raset_tx, portMAX_DELAY);
            if (err == ESP_OK) queued++;
        }
    }

    if (err == ESP_OK) {
        memset(&slot->color_tx, 0, sizeof(slot->color_tx));
        slot->color_tx.cmd = p->cfg.qspi_op_color;
        slot->color_tx.addr = ((uint32_t)(is_first_slice ? LCD_CMD_RAMWR : LCD_CMD_RAMWRC) << 8);
        slot->color_tx.length = count * 16u;
        slot->color_tx.tx_buffer = slot->buf;
        slot->color_tx.flags = SPI_TRANS_MODE_QIO;
        err = spi_device_queue_trans(p->cfg.spi_dev, &slot->color_tx, portMAX_DELAY);
        if (err == ESP_OK) queued++;
    }

    if (queued > 0u) {
        slot->tx_rem = queued;
        p->ring_tail = (uint8_t)((p->ring_tail + 1u) % p->ring_count);
        p->ring_used++;
    }
    return err;
}

static int64_t esp32_now_us(void *ctx)
{
    (void)ctx;
    return esp_timer_get_time();
}

static void esp32_flush_rect(void *ctx, const uint16_t *px, int32_t stride,
                             int32_t x0, int32_t y0, int32_t x1, int32_t y1)
{
    lume_plat_esp32_t *p = (lume_plat_esp32_t *)ctx;
    if (p == NULL || p->cfg.spi_dev == NULL || px == NULL || stride <= 0 ||
        p->ring_count == 0u || p->buf_pixels <= 0) {
        return;
    }
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > p->cfg.width) x1 = p->cfg.width;
    if (y1 > p->cfg.height) y1 = p->cfg.height;
    if (x0 >= x1 || y0 >= y1) return;

    if (p->cfg.align_2px) {
        x0 &= ~1;
        y0 &= ~1;
        x1 = (x1 + 1) & ~1;
        y1 = (y1 + 1) & ~1;
        if (x1 > p->cfg.width) x1 = p->cfg.width;
        if (y1 > p->cfg.height) y1 = p->cfg.height;
        if (x0 >= x1 || y0 >= y1) return;
    }

    const int32_t rw = x1 - x0;
    int32_t band_rows = p->buf_pixels / rw;
    if (band_rows > p->cfg.height) band_rows = p->cfg.height;
    if (p->cfg.align_2px) {
        band_rows &= ~1;
        if (band_rows < 2) band_rows = 2;
    } else if (band_rows < 1) {
        band_rows = 1;
    }

    int first = 1;
    for (int32_t y = y0; y < y1; y += band_rows) {
        int32_t rows = (y1 - y < band_rows) ? (y1 - y) : band_rows;
        size_t count = (size_t)rw * (size_t)rows;
        lume_plat_esp32_slot_t *slot = acquire_ring_slot(p);
        uint16_t *buf = slot->buf;
        if (x0 == 0 && rw == stride) {
            copy_swap_rgb565(buf, px + (size_t)y * (size_t)stride, count);
        } else {
            for (int32_t r = 0; r < rows; r++) {
                copy_swap_rgb565(buf + (size_t)r * (size_t)rw,
                                 px + (size_t)(y + r) * (size_t)stride + (size_t)x0,
                                 (size_t)rw);
            }
        }
        esp_err_t err = submit_ring_slot(p, slot, count, x0, x1, y0, y1, first);
        first = 0;
        if (err != ESP_OK) {
            ESP_LOGE("lume-esp32", "QSPI flush failed at y=%d: %s",
                     (int)y, esp_err_to_name(err));
            return;
        }
    }
}

static void esp32_log(void *ctx, lume_log_level_t level, const char *tag,
                      const char *fmt, va_list args)
{
    (void)ctx;
    char msg[192];
    vsnprintf(msg, sizeof(msg), fmt, args);
    const char *t = tag ? tag : "lume-render";
    switch (level) {
    case LUME_LOG_ERROR: ESP_LOGE(t, "%s", msg); break;
    case LUME_LOG_WARN:  ESP_LOGW(t, "%s", msg); break;
    case LUME_LOG_DEBUG: ESP_LOGD(t, "%s", msg); break;
    default:             ESP_LOGI(t, "%s", msg); break;
    }
}

esp_err_t lume_plat_esp32_init(lume_plat_esp32_t *port,
                               const lume_plat_esp32_cfg_t *cfg)
{
    if (port == NULL || cfg == NULL || cfg->spi_dev == NULL ||
        cfg->width <= 0 || cfg->height <= 0) {
        return ESP_ERR_INVALID_ARG;
    }
    memset(port, 0, sizeof(*port));
    port->cfg = *cfg;
    if (port->cfg.qspi_op_cmd == 0u) port->cfg.qspi_op_cmd = 0x02u;
    if (port->cfg.qspi_op_color == 0u) port->cfg.qspi_op_color = 0x32u;
    if (port->cfg.band_lines == 0u) port->cfg.band_lines = 20u;

    uint8_t want = port->cfg.ring_slots;
    if (want < 2u) want = 2u;
    if (want > LUME_ESP32_RING_MAX) want = LUME_ESP32_RING_MAX;

    const uint32_t caps = MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA | MALLOC_CAP_8BIT;
    size_t bytes = (size_t)port->cfg.width * (size_t)port->cfg.band_lines * sizeof(uint16_t);
    uint8_t nbuf = 0u;
    for (uint8_t i = 0; i < want; i++) {
        if (i >= 2u && heap_caps_get_free_size(caps) < bytes + 65536u) {
            break;
        }
        uint16_t *b = (uint16_t *)heap_caps_malloc(bytes, caps);
        if (b == NULL) {
            break;
        }
        port->ring[i].buf = b;
        nbuf++;
    }
    if (nbuf < 2u) {
        for (uint8_t i = 0; i < nbuf; i++) {
            free(port->ring[i].buf);
            port->ring[i].buf = NULL;
        }
        return ESP_ERR_NO_MEM;
    }
    port->ring_count = nbuf;
    port->buf_pixels = port->cfg.width * (int32_t)port->cfg.band_lines;

    lume_plat_ops_t ops = {
        .now_us = esp32_now_us,
        .flush_rect = esp32_flush_rect,
        .log = esp32_log,
        .ctx = port,
    };
    lume_plat_set_ops(&ops);
    return ESP_OK;
}

void lume_plat_esp32_drain(lume_plat_esp32_t *port)
{
    if (port == NULL) return;
    while (port->ring_used > 0u) {
        (void)recycle_oldest_slot(port, portMAX_DELAY);
    }
}

void lume_plat_esp32_deinit(lume_plat_esp32_t *port)
{
    if (port == NULL) return;
    lume_plat_esp32_drain(port);
    for (uint8_t i = 0; i < port->ring_count; i++) {
        free(port->ring[i].buf);
        port->ring[i].buf = NULL;
    }
    port->ring_count = 0u;
}

#endif /* ESP_PLATFORM */
