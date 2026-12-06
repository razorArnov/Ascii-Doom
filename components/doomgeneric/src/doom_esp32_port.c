#include "doom_esp32.h"

#include <string.h>
#include "esp_attr.h"

#include "doomgeneric.h"
#include "doomkeys.h"
#include "doomstat.h"
#include "d_items.h"
#include "d_main.h"
#include "i_swap.h"
#include "m_argv.h"
#include "v_patch.h"

extern bool menuactive;
extern int totalkills;
void dg_Create(void);
void D_DoomMain(void);
int ST_GetCurrentFaceIndex(void);
const patch_t *ST_GetFacePatch(int idx);
uint16_t I_PaletteIndexToRGB565(byte idx);

void doom_idf_port_lock(void);
void doom_idf_port_unlock(void);
void doom_idf_sleep_ms(uint32_t ms);
uint32_t doom_idf_get_ticks_ms(void);
void doom_idf_log_info(const char *msg);

static const char ASCII_GRAD[] =
    " .'`^\",:;Il!i><~+_-?][}{1)(|\\/tfjrxnuvczXYUJCLQ0OZmwqpdbkhao*#MW&8%B@$";

#define KEY_Q_LEN 64
typedef struct {
    uint8_t pressed;
    unsigned char key;
} doom_key_ev_t;

static doom_key_ev_t s_key_q[KEY_Q_LEN];
static uint8_t s_q_head = 0;
static uint8_t s_q_tail = 0;

static volatile uint32_t s_touch_mask = 0;
static volatile uint32_t s_touch_latched = 0;
static volatile uint32_t s_web_mask = 0;
static uint32_t s_prev_mask = 0;

static EXT_RAM_BSS_ATTR uint8_t s_ascii_fbs[3][DOOM_ASCII_BYTES];
static uint8_t s_fb_latest = 0;
static uint8_t s_fb_reading = 255;
static uint8_t s_fb_writing = 1;
static uint32_t s_frame_seq = 0;
static uint8_t s_wad_ready = 0;

void doom_esp_set_wad_ready(uint8_t ready)
{
    s_wad_ready = ready;
}

static void push_key_unlocked(uint8_t pressed, unsigned char doom_key)
{
    uint8_t next = (uint8_t)((s_q_head + 1) % KEY_Q_LEN);
    if (next == s_q_tail) {
        return;
    }
    s_key_q[s_q_head] = (doom_key_ev_t){ .pressed = pressed, .key = doom_key };
    s_q_head = next;
}

void doom_esp_send_raw_key(int pressed, unsigned char doom_key)
{
    doom_idf_port_lock();
    push_key_unlocked(pressed ? 1 : 0, doom_key);
    doom_idf_port_unlock();
}

void doom_esp_set_touch_mask(uint32_t mask)
{
    doom_idf_port_lock();
    s_touch_latched |= (mask & ~s_touch_mask);
    s_touch_mask = mask;
    doom_idf_port_unlock();
}

void doom_esp_set_web_mask(uint32_t mask)
{
    doom_idf_port_lock();
    s_web_mask = mask;
    doom_idf_port_unlock();
}

uint32_t doom_esp_get_frame(uint8_t *out_buf)
{
    doom_idf_port_lock();
    uint8_t ridx = s_fb_latest;
    uint32_t seq = s_frame_seq;
    s_fb_reading = ridx;
    doom_idf_port_unlock();

    memcpy(out_buf, s_ascii_fbs[ridx], DOOM_ASCII_BYTES);

    doom_idf_port_lock();
    s_fb_reading = 255;
    doom_idf_port_unlock();
    return seq;
}

void doom_esp_get_hud(doom_hud_t *out_hud)
{
    memset(out_hud, 0, sizeof(*out_hud));
    doom_idf_port_lock();
    out_hud->active_mask = s_touch_mask | s_web_mask;
    out_hud->frame_seq = s_frame_seq;
    out_hud->wad_ready = s_wad_ready;
    doom_idf_port_unlock();

    out_hud->gamestate = (uint8_t)gamestate;
    out_hud->menu_active = menuactive ? 1 : 0;

    if (playeringame[consoleplayer]) {
        player_t *p = &players[consoleplayer];
        out_hud->health = p->health;
        out_hud->armor = p->armorpoints;
        out_hud->ready_weapon = (int32_t)p->readyweapon;
        ammotype_t at = weaponinfo[p->readyweapon].ammo;
        if (at != am_noammo && at < NUMAMMO) {
            out_hud->ammo = p->ammo[at];
            out_hud->max_ammo = p->maxammo[at];
        } else {
            out_hud->ammo = -1;
            out_hud->max_ammo = 0;
        }
        out_hud->kills = p->killcount;
        out_hud->total_kills = totalkills;
        out_hud->damage_flash = p->damagecount;
        out_hud->bonus_flash = p->bonuscount;
        for (int i = 0; i < 6 && i < NUMCARDS; i++) {
            out_hud->cards[i] = p->cards[i] ? 1 : 0;
        }
        for (int i = 0; i < 9 && i < NUMWEAPONS; i++) {
            out_hud->weapons[i] = p->weaponowned[i] ? 1 : 0;
        }
    }
}

int doom_esp_get_face_index(void)
{
    return ST_GetCurrentFaceIndex();
}

int doom_esp_get_face(uint16_t *out_rgb565, int *out_w, int *out_h, uint16_t bg_rgb565)
{
    int idx = ST_GetCurrentFaceIndex();
    if (idx < 0 || !out_rgb565) {
        return -1;
    }
    const patch_t *patch = ST_GetFacePatch(idx);
    if (!patch) {
        return -1;
    }

    int w = SHORT(patch->width);
    int h = SHORT(patch->height);
    if (w <= 0 || h <= 0 || w > DOOM_FACE_MAX_W || h > DOOM_FACE_MAX_H) {
        return -1;
    }

    for (int i = 0; i < w * h; i++) {
        out_rgb565[i] = bg_rgb565;
    }

    for (int col = 0; col < w; col++) {
        const column_t *column = (const column_t *)((const byte *)patch + LONG(patch->columnofs[col]));
        while (column->topdelta != 0xff) {
            const byte *source = (const byte *)column + 3;
            int y = column->topdelta;
            int count = column->length;
            while (count-- > 0) {
                if (y >= 0 && y < h) {
                    out_rgb565[y * w + col] = I_PaletteIndexToRGB565(*source);
                }
                source++;
                y++;
            }
            column = (const column_t *)((const byte *)column + column->length + 4);
        }
    }

    if (out_w) *out_w = w;
    if (out_h) *out_h = h;
    return idx;
}

void DG_Init(void)
{
    doom_idf_log_info("DOOMGeneric initialized at 160x100 -> 160x50 ASCII+RGB332");
}

void DG_DrawFrame(void)
{
    const unsigned grad_len = (unsigned)(sizeof(ASCII_GRAD) - 1);
    const uint32_t *src = DG_ScreenBuffer;
    if (!src) return;

    doom_idf_port_lock();
    uint8_t write_idx = s_fb_writing;
    doom_idf_port_unlock();

    uint8_t *dst = s_ascii_fbs[write_idx];
    const unsigned src_w = DOOMGENERIC_RESX;
    const unsigned src_h = DOOMGENERIC_RESY;

    for (unsigned row = 0; row < DOOM_ASCII_ROWS; row++) {
        unsigned sy0 = (row * src_h) / DOOM_ASCII_ROWS;
        unsigned sy1 = (sy0 + 1 < src_h) ? (sy0 + 1) : sy0;

        for (unsigned col = 0; col < DOOM_ASCII_COLS; col++) {
            unsigned sx = (col * src_w) / DOOM_ASCII_COLS;
            uint32_t p0 = src[sy0 * src_w + sx];
            uint32_t p1 = src[sy1 * src_w + sx];

            uint32_t r = (((p0 >> 16) & 0xFF) + ((p1 >> 16) & 0xFF)) >> 1;
            uint32_t g = (((p0 >> 8)  & 0xFF) + ((p1 >> 8)  & 0xFF)) >> 1;
            uint32_t b = ((p0 & 0xFF) + (p1 & 0xFF)) >> 1;

            uint32_t luma = (r * 77 + g * 150 + b * 29) >> 8;
            unsigned idx = (luma * (grad_len - 1)) / 255;
            if (idx >= grad_len) idx = grad_len - 1;

            uint8_t rgb332 = (uint8_t)((r & 0xE0) | ((g & 0xE0) >> 3) | (b >> 6));
            size_t off = (row * DOOM_ASCII_COLS + col) * 2;
            dst[off + 0] = (uint8_t)ASCII_GRAD[idx];
            dst[off + 1] = rgb332;
        }
    }

    doom_idf_port_lock();
    s_fb_latest = write_idx;
    s_frame_seq++;
    for (uint8_t cand = 0; cand < 3; cand++) {
        if (cand != s_fb_latest && cand != s_fb_reading) {
            s_fb_writing = cand;
            break;
        }
    }
    doom_idf_port_unlock();
}

void DG_SleepMs(uint32_t ms)
{
    doom_idf_sleep_ms(ms);
}

uint32_t DG_GetTicksMs(void)
{
    return doom_idf_get_ticks_ms();
}

void DG_ReadInput(void)
{
    static const struct {
        uint32_t bit;
        unsigned char doom_key;
    } map[] = {
        { DOOM_BTN_UP,       KEY_UPARROW },
        { DOOM_BTN_DOWN,     KEY_DOWNARROW },
        { DOOM_BTN_LEFT,     KEY_LEFTARROW },
        { DOOM_BTN_RIGHT,    KEY_RIGHTARROW },
        { DOOM_BTN_STRAFE_L, KEY_STRAFE_L },
        { DOOM_BTN_STRAFE_R, KEY_STRAFE_R },
        { DOOM_BTN_FIRE,     KEY_FIRE },
        { DOOM_BTN_USE,      KEY_USE },
        { DOOM_BTN_ENTER,    KEY_ENTER },
        { DOOM_BTN_ESCAPE,   KEY_ESCAPE },
        { DOOM_BTN_SPEED,    KEY_RSHIFT },
        { DOOM_BTN_TAB,      KEY_TAB },
        { DOOM_BTN_Y,        'y' },
    };

    doom_idf_port_lock();
    uint32_t cur = s_touch_mask | s_web_mask | s_touch_latched;
    s_touch_latched = 0;
    uint32_t diff = cur ^ s_prev_mask;

    for (size_t i = 0; i < sizeof(map) / sizeof(map[0]); i++) {
        if (diff & map[i].bit) {
            uint8_t pressed = (cur & map[i].bit) ? 1 : 0;
            push_key_unlocked(pressed, map[i].doom_key);
        }
    }

    if ((diff & DOOM_BTN_WEAP_NEXT) && (cur & DOOM_BTN_WEAP_NEXT)) {
        if (playeringame[consoleplayer]) {
            player_t *p = &players[consoleplayer];
            int cur_w = (int)p->readyweapon;
            for (int step = 1; step <= 7; step++) {
                int cand = (cur_w + step) % 7;
                if (p->weaponowned[cand]) {
                    unsigned char wk = (unsigned char)('1' + cand);
                    push_key_unlocked(1, wk);
                    push_key_unlocked(0, wk);
                    break;
                }
            }
        }
    }

    s_prev_mask = cur;
    doom_idf_port_unlock();
}

int DG_GetKey(int *pressed, unsigned char *key)
{
    int ret = 0;
    doom_idf_port_lock();
    if (s_q_tail != s_q_head) {
        *pressed = s_key_q[s_q_tail].pressed ? 1 : 0;
        *key = s_key_q[s_q_tail].key;
        s_q_tail = (uint8_t)((s_q_tail + 1) % KEY_Q_LEN);
        ret = 1;
    }
    doom_idf_port_unlock();
    return ret;
}

void DG_SetWindowTitle(const char *title)
{
    doom_idf_log_info(title);
}

void doom_esp_run_main(void)
{
    static char arg0[] = "doom-ascii";
    static char arg1[] = "-iwad";
    static char arg2[] = "doom1.wad";
    static char arg3[] = "-scaling";
    static char arg4[] = "2";
    static char *argv_esp[] = { arg0, arg1, arg2, arg3, arg4, NULL };

    myargc = 5;
    myargv = argv_esp;

    dg_Create();
    D_DoomMain();
}
