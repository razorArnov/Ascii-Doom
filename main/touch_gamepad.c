#include "touch_gamepad.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "rgb_lcd_port.h"
#include "gt911.h"
#include "doom_esp32.h"

static const char *TAG = "touch_gamepad";

#define LCD_W EXAMPLE_LCD_H_RES
#define LCD_H EXAMPLE_LCD_V_RES
#define FB_BYTES (LCD_W * LCD_H * sizeof(uint16_t))

/* RGB565 Palette */
#define C_BG          0x0841
#define C_PANEL       0x18E3
#define C_PANEL_DARK  0x10A2
#define C_WELL        0x0861
#define C_BORDER      0x4A69
#define C_BORDER_HI   0x8C71
#define C_TEXT        0xEF7D
#define C_GREEN       0x2EE6
#define C_AMBER       0xFD20
#define C_RED_DARK    0x7800
#define C_RED_MID     0xA000
#define C_RED_BRIGHT  0xFB26
#define C_BLUE        0x24BE
#define C_BLUE_DARK   0x124C
#define C_BLUE_MID    0x1B36
#define C_CYAN        0x3F7F
#define C_YELLOW      0xFFE0
#define C_GOLD        0xFEA0

/* Circular action buttons (Right column) */
#define FIRE_CX       654
#define FIRE_CY       142
#define FIRE_R        104

#define USE_CX        654
#define USE_CY        362
#define USE_R         84

typedef struct {
    int16_t x, y, w, h;
    uint32_t bit;
    const char *label;
    const char *sub;
    uint16_t base_col;
    uint16_t active_col;
    uint8_t scale;
} rect_btn_t;

static const rect_btn_t s_rect_btns[] = {
    /* Left 4-Way Arrow D-Pad (NULL label draws crisp geometric arrow triangle) */
    { 107,  46,  86,  86, DOOM_BTN_UP,       NULL,    NULL, 0x2965, C_GREEN, 2 },
    { 107, 234,  86,  86, DOOM_BTN_DOWN,     NULL,    NULL, 0x2965, C_GREEN, 2 },
    {  16, 140,  86,  86, DOOM_BTN_LEFT,     NULL,    NULL, 0x2965, C_GREEN, 2 },
    { 198, 140,  86,  86, DOOM_BTN_RIGHT,    NULL,    NULL, 0x2965, C_GREEN, 2 },
    /* Left bottom Strafe */
    {  18, 368, 126,  86, DOOM_BTN_STRAFE_L, "STR <", NULL, 0x2145, C_CYAN,  2 },
    { 156, 368, 126,  86, DOOM_BTN_STRAFE_R, "> STR", NULL, 0x2145, C_CYAN,  2 },
    /* Center bottom Menu / OK */
    { 312, 390,  86,  66, DOOM_BTN_ESCAPE,   "MENU",  NULL, 0x2945, C_AMBER, 2 },
    { 410, 390,  86,  66, DOOM_BTN_ENTER,    "OK",    NULL, 0x1B24, C_GREEN, 2 },
};

#define NUM_RECT_BTNS (sizeof(s_rect_btns) / sizeof(s_rect_btns[0]))

/* Compact 8x8 ASCII font for 0x20..0x5F */
static const uint8_t FONT8X8[64][8] = {
    {0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00},
    {0x18,0x3C,0x3C,0x18,0x18,0x00,0x18,0x00},
    {0x6C,0x6C,0x24,0x00,0x00,0x00,0x00,0x00},
    {0x6C,0x6C,0xFE,0x6C,0xFE,0x6C,0x6C,0x00},
    {0x18,0x3E,0x60,0x3C,0x06,0x7C,0x18,0x00},
    {0x00,0xC6,0xCC,0x18,0x30,0x66,0xC6,0x00},
    {0x38,0x6C,0x38,0x76,0xDC,0xCC,0x76,0x00},
    {0x18,0x18,0x30,0x00,0x00,0x00,0x00,0x00},
    {0x0C,0x18,0x30,0x30,0x30,0x18,0x0C,0x00},
    {0x30,0x18,0x0C,0x0C,0x0C,0x18,0x30,0x00},
    {0x00,0x66,0x3C,0xFF,0x3C,0x66,0x00,0x00},
    {0x00,0x18,0x18,0x7E,0x18,0x18,0x00,0x00},
    {0x00,0x00,0x00,0x00,0x00,0x18,0x18,0x30},
    {0x00,0x00,0x00,0x7E,0x00,0x00,0x00,0x00},
    {0x00,0x00,0x00,0x00,0x00,0x18,0x18,0x00},
    {0x06,0x0C,0x18,0x30,0x60,0xC0,0x80,0x00},
    {0x7C,0xC6,0xCE,0xDE,0xF6,0xE6,0x7C,0x00},
    {0x18,0x38,0x18,0x18,0x18,0x18,0x7E,0x00},
    {0x7C,0xC6,0x06,0x1C,0x30,0x60,0xFE,0x00},
    {0x7C,0xC6,0x06,0x3C,0x06,0xC6,0x7C,0x00},
    {0x1C,0x3C,0x6C,0xCC,0xFE,0x0C,0x1E,0x00},
    {0xFE,0xC0,0xFC,0x06,0x06,0xC6,0x7C,0x00},
    {0x38,0x60,0xC0,0xFC,0xC6,0xC6,0x7C,0x00},
    {0xFE,0xC6,0x0C,0x18,0x30,0x30,0x30,0x00},
    {0x7C,0xC6,0xC6,0x7C,0xC6,0xC6,0x7C,0x00},
    {0x7C,0xC6,0xC6,0x7E,0x06,0x0C,0x78,0x00},
    {0x00,0x18,0x18,0x00,0x00,0x18,0x18,0x00},
    {0x00,0x18,0x18,0x00,0x00,0x18,0x18,0x30},
    {0x0C,0x18,0x30,0x60,0x30,0x18,0x0C,0x00},
    {0x00,0x00,0x7E,0x00,0x7E,0x00,0x00,0x00},
    {0x60,0x30,0x18,0x0C,0x18,0x30,0x60,0x00},
    {0x7C,0xC6,0x0C,0x18,0x18,0x00,0x18,0x00},
    {0x7C,0xC6,0xDE,0xDE,0xDC,0xC0,0x7C,0x00},
    {0x38,0x6C,0xC6,0xC6,0xFE,0xC6,0xC6,0x00},
    {0xFC,0x66,0x66,0x7C,0x66,0x66,0xFC,0x00},
    {0x3C,0x66,0xC0,0xC0,0xC0,0x66,0x3C,0x00},
    {0xF8,0x6C,0x66,0x66,0x66,0x6C,0xF8,0x00},
    {0xFE,0x62,0x68,0x78,0x68,0x62,0xFE,0x00},
    {0xFE,0x62,0x68,0x78,0x68,0x60,0xF0,0x00},
    {0x3C,0x66,0xC0,0xC0,0xCE,0x66,0x3E,0x00},
    {0xC6,0xC6,0xC6,0xFE,0xC6,0xC6,0xC6,0x00},
    {0x3C,0x18,0x18,0x18,0x18,0x18,0x3C,0x00},
    {0x1E,0x0C,0x0C,0x0C,0xCC,0xCC,0x78,0x00},
    {0xE6,0x66,0x6C,0x78,0x6C,0x66,0xE6,0x00},
    {0xF0,0x60,0x60,0x60,0x62,0x66,0xFE,0x00},
    {0xC6,0xEE,0xFE,0xFE,0xD6,0xC6,0xC6,0x00},
    {0xC6,0xE6,0xF6,0xDE,0xCE,0xC6,0xC6,0x00},
    {0x7C,0xC6,0xC6,0xC6,0xC6,0xC6,0x7C,0x00},
    {0xFC,0x66,0x66,0x7C,0x60,0x60,0xF0,0x00},
    {0x7C,0xC6,0xC6,0xC6,0xD6,0xDC,0x76,0x00},
    {0xFC,0x66,0x66,0x7C,0x6C,0x66,0xE6,0x00},
    {0x7C,0xC6,0xE0,0x78,0x0E,0xC6,0x7C,0x00},
    {0x7E,0x5A,0x18,0x18,0x18,0x18,0x3C,0x00},
    {0xC6,0xC6,0xC6,0xC6,0xC6,0xC6,0x7C,0x00},
    {0xC6,0xC6,0xC6,0xC6,0x6C,0x38,0x10,0x00},
    {0xC6,0xC6,0xD6,0xFE,0xFE,0xEE,0xC6,0x00},
    {0xC6,0x6C,0x38,0x10,0x38,0x6C,0xC6,0x00},
    {0x66,0x66,0x66,0x3C,0x18,0x18,0x3C,0x00},
    {0xFE,0xC6,0x8C,0x18,0x32,0x66,0xFE,0x00},
    {0x3C,0x30,0x30,0x30,0x30,0x30,0x3C,0x00},
    {0xC0,0x60,0x30,0x18,0x0C,0x06,0x02,0x00},
    {0x3C,0x0C,0x0C,0x0C,0x0C,0x0C,0x3C,0x00},
    {0x10,0x38,0x6C,0xC6,0x00,0x00,0x00,0x00},
    {0x00,0x00,0x00,0x00,0x00,0x00,0x00,0xFF},
};

static uint16_t *s_fb1 = NULL;
static uint16_t *s_fb2 = NULL;

static inline void put_px(uint16_t *buf, int x, int y, uint16_t c)
{
    if ((unsigned)x < LCD_W && (unsigned)y < LCD_H) {
        buf[y * LCD_W + x] = c;
    }
}

static void fill_rect(uint16_t *buf, int x, int y, int w, int h, uint16_t c)
{
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > LCD_W) w = LCD_W - x;
    if (y + h > LCD_H) h = LCD_H - y;
    if (w <= 0 || h <= 0) return;

    for (int row = y; row < y + h; row++) {
        uint16_t *dst = &buf[row * LCD_W + x];
        for (int col = 0; col < w; col++) {
            dst[col] = c;
        }
    }
}

static void draw_rect_border(uint16_t *buf, int x, int y, int w, int h, int t, uint16_t c)
{
    fill_rect(buf, x, y, w, t, c);
    fill_rect(buf, x, y + h - t, w, t, c);
    fill_rect(buf, x, y, t, h, c);
    fill_rect(buf, x + w - t, y, t, h, c);
}

static void fill_circle(uint16_t *buf, int cx, int cy, int r, uint16_t c)
{
    int rr = r * r;
    for (int dy = -r; dy <= r; dy++) {
        int dx = (int)sqrtf((float)(rr - dy * dy));
        fill_rect(buf, cx - dx, cy + dy, dx * 2 + 1, 1, c);
    }
}

static void draw_circle_ring(uint16_t *buf, int cx, int cy, int r_out, int thickness, uint16_t c)
{
    int r_in = r_out - thickness;
    if (r_in < 0) r_in = 0;
    int r_out2 = r_out * r_out;
    int r_in2 = r_in * r_in;

    for (int dy = -r_out; dy <= r_out; dy++) {
        int y = cy + dy;
        if ((unsigned)y >= LCD_H) continue;
        int dx_out = (int)sqrtf((float)(r_out2 - dy * dy));
        if (dy * dy >= r_in2) {
            fill_rect(buf, cx - dx_out, y, dx_out * 2 + 1, 1, c);
        } else {
            int dx_in = (int)sqrtf((float)(r_in2 - dy * dy));
            int w = dx_out - dx_in + 1;
            if (w > 0) {
                fill_rect(buf, cx - dx_out, y, w, 1, c);
                fill_rect(buf, cx + dx_in, y, w, 1, c);
            }
        }
    }
}

static void draw_char(uint16_t *buf, int x, int y, char ch, uint16_t color, int scale)
{
    if (ch >= 'a' && ch <= 'z') ch -= 32;
    if (ch < 0x20 || ch > 0x5F) ch = '?';
    const uint8_t *glyph = FONT8X8[ch - 0x20];

    for (int r = 0; r < 8; r++) {
        uint8_t row_bits = glyph[r];
        if (!row_bits) continue;
        for (int c = 0; c < 8; c++) {
            if (row_bits & (0x80 >> c)) {
                if (scale == 1) {
                    put_px(buf, x + c, y + r, color);
                } else {
                    fill_rect(buf, x + c * scale, y + r * scale, scale, scale, color);
                }
            }
        }
    }
}

static void draw_text(uint16_t *buf, int x, int y, const char *s, uint16_t color, int scale)
{
    while (*s) {
        draw_char(buf, x, y, *s++, color, scale);
        x += 8 * scale;
    }
}

static void draw_text_centered(uint16_t *buf, int rx, int ry, int rw, int rh, const char *s, uint16_t color, int scale)
{
    int tw = (int)strlen(s) * 8 * scale;
    int th = 8 * scale;
    int tx = rx + (rw - tw) / 2;
    int ty = ry + (rh - th) / 2;
    draw_text(buf, tx, ty, s, color, scale);
}

static void draw_arrow_tri(uint16_t *buf, int cx, int cy, uint32_t bit, uint16_t col)
{
    const int half = 18;
    if (bit == DOOM_BTN_UP) {
        for (int r = 0; r <= half * 2; r++) {
            int w = (r * half) / (half * 2);
            fill_rect(buf, cx - w, cy - half + r, w * 2 + 1, 1, col);
        }
    } else if (bit == DOOM_BTN_DOWN) {
        for (int r = 0; r <= half * 2; r++) {
            int w = ((half * 2 - r) * half) / (half * 2);
            fill_rect(buf, cx - w, cy - half + r, w * 2 + 1, 1, col);
        }
    } else if (bit == DOOM_BTN_LEFT) {
        for (int c = 0; c <= half * 2; c++) {
            int h = (c * half) / (half * 2);
            fill_rect(buf, cx - half + c, cy - h, 1, h * 2 + 1, col);
        }
    } else if (bit == DOOM_BTN_RIGHT) {
        for (int c = 0; c <= half * 2; c++) {
            int h = ((half * 2 - c) * half) / (half * 2);
            fill_rect(buf, cx - half + c, cy - h, 1, h * 2 + 1, col);
        }
    }
}

static void draw_rect_btn(uint16_t *buf, const rect_btn_t *b, bool pressed)
{
    uint16_t fill = pressed ? b->active_col : b->base_col;
    uint16_t border = pressed ? C_TEXT : C_BORDER_HI;
    uint16_t txt_col = pressed ? C_BG : C_TEXT;

    fill_rect(buf, b->x, b->y, b->w, b->h, fill);
    draw_rect_border(buf, b->x, b->y, b->w, b->h, pressed ? 3 : 2, border);
    if (b->label) {
        draw_text_centered(buf, b->x, b->y, b->w, b->h, b->label, txt_col, b->scale);
    } else {
        draw_arrow_tri(buf, b->x + b->w / 2, b->y + b->h / 2, b->bit, txt_col);
    }
}

static void draw_circle_btn(uint16_t *buf, int cx, int cy, int r, const char *label, const char *sub,
                            uint16_t outer_col, uint16_t inner_col, uint16_t active_col,
                            int scale, bool pressed)
{
    uint16_t rim = pressed ? C_TEXT : C_BORDER_HI;
    uint16_t body = pressed ? active_col : outer_col;
    uint16_t core = pressed ? active_col : inner_col;
    uint16_t txt = pressed ? C_BG : C_TEXT;

    fill_circle(buf, cx, cy, r - 12, core);
    draw_circle_ring(buf, cx, cy, r, 12, body);
    draw_circle_ring(buf, cx, cy, r, pressed ? 5 : 3, rim);
    draw_circle_ring(buf, cx, cy, r - 12, 2, pressed ? C_TEXT : outer_col);

    if (sub) {
        draw_text_centered(buf, cx - r, cy - 28, r * 2, 32, label, txt, scale);
        draw_text_centered(buf, cx - r, cy + 16, r * 2, 20, sub, txt, (scale >= 4) ? 2 : 1);
    } else {
        draw_text_centered(buf, cx - r, cy - r, r * 2, r * 2, label, txt, scale);
    }
}

static void build_static_canvas(uint16_t *buf)
{
    fill_rect(buf, 0, 0, LCD_W, LCD_H, C_BG);

    /* Left Panel: 4-Way Arrow D-Pad + Strafe */
    fill_rect(buf, 8, 8, 284, 464, C_PANEL_DARK);
    draw_rect_border(buf, 8, 8, 284, 464, 2, C_BORDER);
    fill_rect(buf, 107, 140, 86, 86, C_WELL);
    draw_rect_border(buf, 107, 140, 86, 86, 1, C_BORDER);

    /* Center Panel: HP/Armor/Ammo/Kills + Real-Time DOOM Face + MENU/OK */
    fill_rect(buf, 300, 8, 208, 464, C_PANEL);
    draw_rect_border(buf, 300, 8, 208, 464, 2, C_BORDER);
    fill_rect(buf, 312, 174, 184, 2, C_BORDER);
    fill_rect(buf, 314, 182, 180, 194, 0x1082);
    draw_rect_border(buf, 314, 182, 180, 194, 2, C_BORDER_HI);

    /* Right Panel: Circular FIRE & USE */
    fill_rect(buf, 516, 8, 276, 464, C_PANEL_DARK);
    draw_rect_border(buf, 516, 8, 276, 464, 2, C_BORDER);

    for (size_t i = 0; i < NUM_RECT_BTNS; i++) {
        draw_rect_btn(buf, &s_rect_btns[i], false);
    }
    draw_circle_btn(buf, FIRE_CX, FIRE_CY, FIRE_R, "FIRE", "SHOOT",
                    C_RED_DARK, C_RED_MID, C_RED_BRIGHT, 4, false);
    draw_circle_btn(buf, USE_CX, USE_CY, USE_R, "USE", "DOOR",
                    C_BLUE_DARK, C_BLUE_MID, C_BLUE, 3, false);
}

static void draw_bar(uint16_t *buf, int x, int y, int w, int h, int val, int max_val, uint16_t col)
{
    fill_rect(buf, x, y, w, h, C_BG);
    if (max_val <= 0) max_val = 100;
    int fill_w = (val * w) / max_val;
    if (fill_w < 0) fill_w = 0;
    if (fill_w > w) fill_w = w;
    if (fill_w > 0) fill_rect(buf, x, y, fill_w, h, col);
    draw_rect_border(buf, x, y, w, h, 1, C_BORDER);
}

static void draw_scaled_face(uint16_t *buf, const uint16_t *face, int fw, int fh)
{
    const int box_x = 316;
    const int box_y = 184;
    const int box_w = 176;
    const int box_h = 190;
    const uint16_t bg = 0x1082;

    int scale = box_w / fw;
    int sh = box_h / fh;
    if (sh < scale) scale = sh;
    if (scale < 1) scale = 1;

    int dw = fw * scale;
    int dh = fh * scale;
    int ox = box_x + (box_w - dw) / 2;
    int oy = box_y + (box_h - dh) / 2;

    fill_rect(buf, box_x, box_y, box_w, box_h, bg);
    for (int fy = 0; fy < fh; fy++) {
        for (int fx = 0; fx < fw; fx++) {
            uint16_t px = face[fy * fw + fx];
            if (px != bg) {
                fill_rect(buf, ox + fx * scale, oy + fy * scale, scale, scale, px);
            }
        }
    }
}

typedef struct {
    bool initialized;
    uint32_t btn_mask;
    uint8_t wad_ready;
    int32_t health;
    int32_t armor;
    int32_t ammo;
    int32_t kills;
    int32_t total_kills;
    int face_idx;
    uint8_t flash_state;
    uint8_t border;
} hud_cache_t;

static bool hud_dirty(const hud_cache_t *c, const doom_hud_t *hud, int fidx, uint8_t flash_state)
{
    if (!c->initialized) return true;
    if (hud->active_mask != c->btn_mask) return true;
    if (hud->wad_ready != c->wad_ready) return true;
    if (hud->health != c->health || hud->armor != c->armor) return true;
    if (hud->ammo != c->ammo || hud->kills != c->kills || hud->total_kills != c->total_kills) return true;
    if (fidx >= 0 && (fidx != c->face_idx || flash_state != c->flash_state)) return true;
    if (flash_state != c->border) return true;
    return false;
}

static void draw_hud(uint16_t *buf, const doom_hud_t *hud, hud_cache_t *c)
{
    char txt[32];
    uint32_t cur_mask = hud->active_mask;
    uint32_t diff_mask = c->initialized ? (cur_mask ^ c->btn_mask) : 0xFFFFFFFFU;

    /* Update rectangular buttons (4 Arrows, Strafe L/R, Menu, OK) */
    if (diff_mask) {
        for (size_t i = 0; i < NUM_RECT_BTNS; i++) {
            if (diff_mask & s_rect_btns[i].bit) {
                draw_rect_btn(buf, &s_rect_btns[i], (cur_mask & s_rect_btns[i].bit) != 0);
            }
        }
    }

    /* Update Circular FIRE / USE buttons */
    if (!c->initialized || (diff_mask & DOOM_BTN_FIRE)) {
        draw_circle_btn(buf, FIRE_CX, FIRE_CY, FIRE_R, "FIRE", "SHOOT",
                        C_RED_DARK, C_RED_MID, C_RED_BRIGHT, 4,
                        (cur_mask & DOOM_BTN_FIRE) != 0);
    }
    if (!c->initialized || (diff_mask & DOOM_BTN_USE)) {
        draw_circle_btn(buf, USE_CX, USE_CY, USE_R, "USE", "DOOR",
                        C_BLUE_DARK, C_BLUE_MID, C_BLUE, 3,
                        (cur_mask & DOOM_BTN_USE) != 0);
    }
    c->btn_mask = cur_mask;

    const int hx = 312;
    if (!hud->wad_ready) {
        if (!c->initialized || c->wad_ready != hud->wad_ready) {
            fill_rect(buf, hx, 24, 184, 30, C_PANEL);
            draw_text(buf, hx, 28, "LOADING...", C_AMBER, 2);
            c->wad_ready = hud->wad_ready;
        }
        c->initialized = true;
        return;
    }
    if (c->wad_ready == 0) {
        c->initialized = false;
    }
    c->wad_ready = hud->wad_ready;

    /* HP */
    if (!c->initialized || hud->health != c->health) {
        fill_rect(buf, hx, 18, 184, 38, C_PANEL);
        uint16_t hp_col = (hud->health > 50) ? C_GREEN : ((hud->health > 25) ? C_AMBER : C_RED_BRIGHT);
        snprintf(txt, sizeof(txt), "HP    %3ld%%", (long)hud->health);
        draw_text(buf, hx, 20, txt, hp_col, 2);
        draw_bar(buf, hx, 40, 184, 12, hud->health, 100, hp_col);
        c->health = hud->health;
    }

    /* ARMOR */
    if (!c->initialized || hud->armor != c->armor) {
        fill_rect(buf, hx, 62, 184, 36, C_PANEL);
        snprintf(txt, sizeof(txt), "ARMOR %3ld%%", (long)hud->armor);
        draw_text(buf, hx, 64, txt, C_CYAN, 2);
        draw_bar(buf, hx, 84, 184, 10, hud->armor, 100, C_CYAN);
        c->armor = hud->armor;
    }

    /* AMMO */
    if (!c->initialized || hud->ammo != c->ammo) {
        fill_rect(buf, hx, 104, 184, 24, C_PANEL);
        if (hud->ammo >= 0) {
            snprintf(txt, sizeof(txt), "AMMO   %3ld", (long)hud->ammo);
        } else {
            snprintf(txt, sizeof(txt), "AMMO   ---");
        }
        draw_text(buf, hx, 108, txt, (hud->ammo == 0) ? C_RED_BRIGHT : C_YELLOW, 2);
        c->ammo = hud->ammo;
    }

    /* KILLS */
    if (!c->initialized || hud->kills != c->kills || hud->total_kills != c->total_kills) {
        fill_rect(buf, hx, 134, 184, 24, C_PANEL);
        snprintf(txt, sizeof(txt), "KILLS %2ld/%-2ld", (long)hud->kills, (long)hud->total_kills);
        draw_text(buf, hx, 138, txt, C_TEXT, 2);
        c->kills = hud->kills;
        c->total_kills = hud->total_kills;
    }

    /* REAL-TIME DOOM FACE */
    uint8_t flash_state = (hud->damage_flash > 0) ? 1 : ((hud->bonus_flash > 0) ? 2 : 0);
    static uint16_t face_buf[DOOM_FACE_MAX_W * DOOM_FACE_MAX_H];
    int fw = 0, fh = 0;
    int fidx = doom_esp_get_face(face_buf, &fw, &fh, 0x1082);
    if (fidx >= 0 && (!c->initialized || fidx != c->face_idx || flash_state != c->flash_state)) {
        draw_scaled_face(buf, face_buf, fw, fh);
        c->face_idx = fidx;
        c->flash_state = flash_state;
    }

    /* Damage / Bonus screen border */
    uint8_t border = flash_state;
    if (!c->initialized || border != c->border) {
        if (border == 1) {
            draw_rect_border(buf, 0, 0, LCD_W, LCD_H, 6, C_RED_BRIGHT);
        } else if (border == 2) {
            draw_rect_border(buf, 0, 0, LCD_W, LCD_H, 6, C_GOLD);
        } else {
            draw_rect_border(buf, 0, 0, LCD_W, LCD_H, 6, C_BG);
        }
        c->border = border;
    }

    c->initialized = true;
}

static uint32_t poll_touch_mask(void)
{
    touch_gt911_point_t pt = touch_gt911_read_point(ESP_LCD_TOUCH_MAX_POINTS);
    uint32_t mask = 0;
    const int rect_pad = 8;

    for (uint8_t p = 0; p < pt.cnt && p < ESP_LCD_TOUCH_MAX_POINTS; p++) {
        int tx = (int)pt.x[p];
        int ty = (int)pt.y[p];

        /* 1. Circular FIRE button */
        int fdx = tx - FIRE_CX;
        int fdy = ty - FIRE_CY;
        if (fdx * fdx + fdy * fdy <= (FIRE_R + 14) * (FIRE_R + 14)) {
            mask |= DOOM_BTN_FIRE;
            continue;
        }

        /* 2. Circular USE button */
        int udx = tx - USE_CX;
        int udy = ty - USE_CY;
        if (udx * udx + udy * udy <= (USE_R + 14) * (USE_R + 14)) {
            mask |= DOOM_BTN_USE;
            continue;
        }

        /* 3. Rect buttons (4 Arrows, Strafe L/R, Menu, OK) */
        for (size_t i = 0; i < NUM_RECT_BTNS; i++) {
            const rect_btn_t *b = &s_rect_btns[i];
            if (tx >= (b->x - rect_pad) && tx <= (b->x + b->w + rect_pad) &&
                ty >= (b->y - rect_pad) && ty <= (b->y + b->h + rect_pad)) {
                mask |= b->bit;
            }
        }
    }

    return mask;
}

static TaskHandle_t s_hud_task = NULL;

static void touch_poll_task(void *arg)
{
    (void)arg;
    ESP_LOGI(TAG, "Touch Poll task started on Core %d (prio 6)", xPortGetCoreID());

    uint32_t prev_mask = 0;
    TickType_t last_wake = xTaskGetTickCount();
    while (1) {
        uint32_t tmask = poll_touch_mask();
        doom_esp_set_touch_mask(tmask);
        if (tmask != prev_mask) {
            prev_mask = tmask;
            if (s_hud_task) {
                xTaskNotifyGive(s_hud_task);
            }
        }
        vTaskDelayUntil(&last_wake, pdMS_TO_TICKS(10));
    }
}

static void touch_gamepad_task(void *arg)
{
    (void)arg;
    ESP_LOGI(TAG, "Touch HUD task started on Core %d (prio 4)", xPortGetCoreID());

    doom_hud_t hud;
    hud_cache_t cache[2];
    hud_cache_t shown;
    memset(cache, 0, sizeof(cache));
    memset(&shown, 0, sizeof(shown));
    bool use_fb2 = true;

    while (1) {
        doom_esp_get_hud(&hud);
        uint8_t flash_state = (hud.damage_flash > 0) ? 1 : ((hud.bonus_flash > 0) ? 2 : 0);
        int fidx = doom_esp_get_face_index();

        /* Only flip buffers if the live state differs from what is currently displayed */
        if (hud_dirty(&shown, &hud, fidx, flash_state)) {
            int idx = use_fb2 ? 1 : 0;
            uint16_t *draw_buf = use_fb2 ? s_fb2 : s_fb1;
            if (hud_dirty(&cache[idx], &hud, fidx, flash_state)) {
                draw_hud(draw_buf, &hud, &cache[idx]);
            }
            waveshare_rgb_lcd_wait_vsync();
            waveshare_rgb_lcd_display((uint8_t *)draw_buf);
            shown = cache[idx];
            use_fb2 = !use_fb2;
        }

        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(33));
    }
}

esp_err_t touch_gamepad_start(void)
{
    void *b1 = NULL;
    void *b2 = NULL;
    waveshare_get_frame_buffer(&b1, &b2);
    if (!b1 || !b2) {
        ESP_LOGE(TAG, "Failed to get RGB LCD double framebuffers");
        return ESP_FAIL;
    }
    s_fb1 = (uint16_t *)b1;
    s_fb2 = (uint16_t *)b2;

    build_static_canvas(s_fb1);
    memcpy(s_fb2, s_fb1, FB_BYTES);
    waveshare_rgb_lcd_display((uint8_t *)s_fb1);

    BaseType_t ok_hud = xTaskCreatePinnedToCore(
        touch_gamepad_task,
        "touch_hud",
        6144,
        NULL,
        4,
        &s_hud_task,
        1
    );
    if (ok_hud != pdPASS) {
        return ESP_ERR_NO_MEM;
    }

    BaseType_t ok_poll = xTaskCreatePinnedToCore(
        touch_poll_task,
        "touch_poll",
        4096,
        NULL,
        6,
        NULL,
        1
    );
    return (ok_poll == pdPASS) ? ESP_OK : ESP_ERR_NO_MEM;
}
