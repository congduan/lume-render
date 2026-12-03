/*
 * ESP32-S3 QSPI async DMA ring-buffer reference port for lume-render.
 *
 * Distilled from Lume's native CO5300 display transport (lume_display_render.c):
 *   - 2-3 internal DMA SRAM ring buffers (ping-pong / triple-buffered async SPI)
 *   - 32-bit word-aligned RGB565 byte-swap on the copy into DMA SRAM
 *   - QSPI 8-bit opcode + 24-bit addr + 4-line QIO pixel stream
 *   - First band emits CASET (0x2A) + RASET (0x2B) + RAMWR (0x2C); continuation
 *     bands emit RAMWRC (0x3C) with zero CASET/RASET bubbles
 *   - Optional 2-pixel coordinate alignment (required by CO5300 panels)
 *
 * This file is an example ESP-IDF reference port. Board initialization (GPIO
 * reset, panel init sequence, touch, PMIC) remains application-owned.
 */
#ifndef LUME_PLAT_ESP32_H
#define LUME_PLAT_ESP32_H

#include "platform.h"

#ifdef ESP_PLATFORM
#include "driver/spi_master.h"
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

#define LUME_ESP32_RING_MAX 3u

typedef struct {
    /* Already-initialized half-duplex QSPI device (command_bits=8, address_bits=24). */
    spi_device_handle_t spi_dev;
    int32_t width;
    int32_t height;
    int32_t col_offset;         /* panel column offset (e.g. 0 or 6) */
    uint8_t qspi_op_cmd;        /* e.g. 0x02 for CO5300 */
    uint8_t qspi_op_color;      /* e.g. 0x32 for CO5300 */
    uint16_t band_lines;        /* DMA band height in lines (e.g. 20) */
    uint8_t ring_slots;         /* 2 or 3 (clamped to [2, LUME_ESP32_RING_MAX]) */
    uint8_t align_2px;          /* non-zero to snap flush coords to even boundaries */
} lume_plat_esp32_cfg_t;

typedef struct {
    uint16_t *buf;
    spi_transaction_t caset_tx;
    spi_transaction_t raset_tx;
    spi_transaction_t color_tx;
    uint8_t tx_rem;
} lume_plat_esp32_slot_t;

typedef struct {
    lume_plat_esp32_cfg_t cfg;
    lume_plat_esp32_slot_t ring[LUME_ESP32_RING_MAX];
    uint8_t ring_count;
    uint8_t ring_head;
    uint8_t ring_tail;
    uint8_t ring_used;
    int32_t buf_pixels;
} lume_plat_esp32_t;

/* Allocate internal DMA SRAM ring buffers and register platform ops
 * (now_us via esp_timer_get_time, flush_rect via async QSPI ring, log via ESP_LOG). */
esp_err_t lume_plat_esp32_init(lume_plat_esp32_t *port,
                               const lume_plat_esp32_cfg_t *cfg);

/* Wait for all queued DMA transfers to complete. */
void lume_plat_esp32_drain(lume_plat_esp32_t *port);

/* Drain in-flight transfers and free ring buffers. */
void lume_plat_esp32_deinit(lume_plat_esp32_t *port);

#ifdef __cplusplus
}
#endif

#endif /* ESP_PLATFORM */
#endif /* LUME_PLAT_ESP32_H */
