/* cc -std=c11 -O2 -Wall -Wextra -Werror -I firmware/components/lume-render/include
 * -I firmware/components/lume-ui-bridge/include tests/lume_render_text.c
 * firmware/components/lume-render/{lume_render,lume_render_text,lume_render_font,lume_render_fonts}.c
 */
#include "lume_render.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

int main(void)
{
    const lume_font_t *faces[] = {&lume_font_14, &lume_font_20, &lume_font_32};
    assert(lume_font_for_size(12) == &lume_font_14);
    assert(lume_font_for_size(18) == &lume_font_20);
    assert(lume_font_for_size(28) == &lume_font_32);
    for (size_t face = 0; face < 3; face++)
        for (uint32_t cp = 0x20; cp <= 0x7e; cp++) {
            const lume_font_t *resolved;
            assert(lume_font_lookup(faces[face], cp, &resolved)->codepoint == cp);
            assert(resolved == faces[face]);
        }
    const lume_font_t *resolved;
    const lume_glyph_t *a = lume_font_lookup(&lume_font_14, 'A', &resolved);
    assert(resolved == &lume_font_14);
    /* Direct source oracle: lv_font_montserrat_14.c U+0041 has these packed
       bytes, adv_w=164, box=12x10, ofs=(-1,0), source gid=34. */
    const uint8_t a_bytes[] = {
        0, 0, 12, 241, 0, 0, 0, 0, 63, 215, 0, 0,
        0, 0, 185, 110, 0, 0, 0, 2, 242, 14, 80, 0,
        0, 9, 160, 7, 208, 0, 0, 31, 48, 0, 244, 0,
        0, 127, 255, 255, 251, 0, 0, 231, 51, 51, 79, 32,
        5, 240, 0, 0, 12, 144, 12, 144, 0, 0, 6, 241,
    };
    assert(a->adv_w == 164 && a->box_w == 12 && a->box_h == 10);
    assert(a->ofs_x == -1 && a->ofs_y == 0 && a->source_gid == 34);
    assert(memcmp(lume_font_14.bitmap + a->bitmap_index, a_bytes, sizeof a_bytes) == 0);
    assert(lume_glyph_coverage(&lume_font_14, a, 5) == 204);
    assert(lume_glyph_coverage(&lume_font_14, a, 6) == 255);
    const lume_glyph_t *v = lume_font_lookup(&lume_font_14, 'V', 0);
    assert(lume_font_advance(&lume_font_14, a, v) == 10); /* LVGL kern -8 in 8.4 */
    puts("PASS ASCII and A packed pixels/metrics/kerning match LVGL source");

    const char *utf = "中A";
    assert(lume_utf8_next(&utf) == 0x4e2d);
    assert(lume_utf8_next(&utf) == 'A');
    assert(lume_utf8_next(&utf) == 0);
    utf = "\xc0\x80";
    assert(lume_utf8_next(&utf) == 0xfffd);
    const lume_glyph_t *zh = lume_font_lookup(&lume_font_14, 0x4e2d, &resolved);
    assert(resolved == &lume_font_16_cjk && zh->box_w == 14 && zh->box_h == 14);
    assert(zh->adv_w == 256 && zh->source_gid == 41);
    const uint8_t zh_bytes[] = {
        0, 13, 0, 0, 0, 208, 0, 21, 94, 85, 71, 255,
        255, 253, 112, 13, 0, 215, 0, 208, 13, 112, 13, 0,
        215, 0, 208, 13, 127, 255, 255, 215, 0, 208, 13, 16,
        13, 0, 64, 0, 208, 0, 0, 13, 0, 0, 0, 208,
        0,
    };
    assert(memcmp(resolved->bitmap + zh->bitmap_index, zh_bytes, sizeof zh_bytes) == 0);
    puts("PASS UTF-8 Chinese/fallback and CJK 2bpp bytes match LVGL source");

    int32_t w, h;
    lume_render_measure(&lume_font_14, "AV", 0, LUME_TEXT_WRAP, &w, &h);
    assert(w == 20 && h == 16); /* A kerned 10 + V rounded 10 */
    lume_render_measure(&lume_font_14, "中", 0, LUME_TEXT_WRAP, &w, &h);
    assert(w == 16 && h == 16); /* LVGL CJK fallback adv=256/16, primary line height */
    lume_render_measure(&lume_font_14, "A\nA", 0, LUME_TEXT_WRAP, &w, &h);
    assert(w == 10 && h == 32);
    lume_render_measure(&lume_font_14, "AAAA", 20, LUME_TEXT_WRAP, &w, &h);
    assert(w <= 20 && h >= 32);
    lume_render_measure(&lume_font_14, "AAAA", 20, LUME_TEXT_DOTS, &w, &h);
    assert(w == 20 && h == 16);
    lume_render_measure(&lume_font_14, "AA AA", 22, LUME_TEXT_WRAP, &w, &h);
    assert(w <= 22 && h == 32);
    lume_render_measure(&lume_font_14, "中中", 8, LUME_TEXT_WRAP, &w, &h);
    assert(w == 8 && h == 32); /* over-wide glyph clips, then wraps */
    puts("PASS measure, newline, wrap and single-line dots");

    uint16_t pixels[64 * 32] = {0};
    lume_draw_cmd_t storage[1] = {{.kind=LUME_DRAW_TEXT, .x=1, .y=1,
        .w=30, .h=16, .utf8="A", .font=&lume_font_14, .color=0xffff}};
    lume_draw_list_t list;
    lume_render_init(&list, storage, 1);
    list.count = 1;
    lume_render_execute(&list, pixels, 64, 32, 64);
    int lit = 0;
    for (size_t i = 0; i < 64 * 32; i++) if (pixels[i]) lit++;
    assert(lit > 0 && list.dirty.valid && list.dirty.x0 == 1);
    int first_left = -1, first_right = -1;
    for (int col = 0; col < 64; col++) for (int row = 0; row < 32; row++)
        if (pixels[row * 64 + col]) {
            if (first_left < 0) first_left = col;
            first_right = col;
        }
    memset(pixels, 0, sizeof pixels);
    storage[0].text_align = LUME_TEXT_RIGHT;
    lume_render_execute(&list, pixels, 64, 32, 64);
    int right_left = -1;
    for (int col = 0; col < 64 && right_left < 0; col++) for (int row = 0; row < 32; row++)
        if (pixels[row * 64 + col]) { right_left = col; break; }
    assert(right_left > first_left && right_left <= first_right + 30);
    storage[0].text_align = LUME_TEXT_LEFT;
    storage[0].utf8 = "AAAA";
    storage[0].w = 20;
    storage[0].text_mode = LUME_TEXT_CLIP;
    memset(pixels, 0, sizeof pixels);
    lume_render_execute(&list, pixels, 64, 32, 64);
    uint16_t clipped[64 * 32]; memcpy(clipped, pixels, sizeof pixels);
    storage[0].text_mode = LUME_TEXT_DOTS;
    memset(pixels, 0, sizeof pixels);
    lume_render_execute(&list, pixels, 64, 32, 64);
    assert(memcmp(clipped, pixels, sizeof pixels) != 0);
    puts("PASS draw-list Latin glyph blit, alignment, dots pixels and dirty bounds");
    storage[0].utf8 = "中"; storage[0].w = 30; storage[0].text_mode = LUME_TEXT_WRAP;
    memset(pixels, 0, sizeof pixels);
    lume_render_execute(&list, pixels, 64, 32, 64);
    assert(pixels[1 * 64 + 8] == 0xffff); /* 2bpp source pixel 6 = coverage 255 */
    assert(pixels[1 * 64 + 9] > 0 && pixels[1 * 64 + 9] < 0xffff);
    puts("PASS CJK 2bpp coverage blits to expected RGB565 pixels");
    storage[0].utf8 = "A"; storage[0].w = 30; storage[0].text_mode = LUME_TEXT_WRAP;

    clock_t start = clock();
    for (int i = 0; i < 10000; i++) lume_render_execute(&list, pixels, 64, 32, 64);
    double ms = 1000.0 * (clock() - start) / CLOCKS_PER_SEC;
    printf("BENCH text: 10000 glyphs / %.3f ms = %.1f glyphs/ms (host CPU)\n",
           ms, 10000.0 / ms);
    return 0;
}
