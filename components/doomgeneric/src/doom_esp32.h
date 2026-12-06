#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define DOOM_ASCII_COLS  160
#define DOOM_ASCII_ROWS  50
/* 2 bytes per cell: [ascii_char, rgb332_color] */
#define DOOM_ASCII_BYTES (DOOM_ASCII_COLS * DOOM_ASCII_ROWS * 2)

/* Bitmask bits shared between 7C Touchscreen and Browser Keyboard */
#define DOOM_BTN_UP        (1U << 0)
#define DOOM_BTN_DOWN      (1U << 1)
#define DOOM_BTN_LEFT      (1U << 2)
#define DOOM_BTN_RIGHT     (1U << 3)
#define DOOM_BTN_STRAFE_L  (1U << 4)
#define DOOM_BTN_STRAFE_R  (1U << 5)
#define DOOM_BTN_FIRE      (1U << 6)
#define DOOM_BTN_USE       (1U << 7)
#define DOOM_BTN_ENTER     (1U << 8)
#define DOOM_BTN_ESCAPE    (1U << 9)
#define DOOM_BTN_SPEED     (1U << 10)
#define DOOM_BTN_TAB       (1U << 11)
#define DOOM_BTN_WEAP_NEXT (1U << 12)
#define DOOM_BTN_Y         (1U << 13)

typedef struct {
    int32_t health;
    int32_t armor;
    int32_t ammo;
    int32_t max_ammo;
    int32_t ready_weapon;
    int32_t kills;
    int32_t total_kills;
    int32_t damage_flash;
    int32_t bonus_flash;
    uint8_t cards[6];      /* blue/yellow/red cards & skulls */
    uint8_t weapons[9];    /* owned weapons */
    uint8_t gamestate;     /* 0=GS_LEVEL, 1=GS_INTERMISSION, 2=GS_FINALE, 3=GS_DEMOSCREEN */
    uint8_t menu_active;
    uint32_t active_mask;
    uint32_t frame_seq;
    uint8_t wad_ready;
} doom_hud_t;

/**
 * @brief Decode DOOM's live status-bar marine face (STF...) into RGB565.
 * @return Current st_faceindex (>= 0), or -1 if HUD graphics are not loaded yet.
 */
#define DOOM_FACE_MAX_W 36
#define DOOM_FACE_MAX_H 36
int doom_esp_get_face_index(void);
int doom_esp_get_face(uint16_t *out_rgb565, int *out_w, int *out_h, uint16_t bg_rgb565);

/**
 * @brief Start real DOOM (doomgeneric) FreeRTOS task pinned to Core 1.
 *        Returns 0 (ESP_OK) on success or negative/non-zero error code.
 */
int doom_esp_start(void);

/**
 * @brief Update touchscreen button mask.
 */
void doom_esp_set_touch_mask(uint32_t mask);

/**
 * @brief Update browser keyboard button mask.
 */
void doom_esp_set_web_mask(uint32_t mask);

/**
 * @brief Queue an explicit single key press/release (e.g. '1'..'7' weapon keys).
 */
void doom_esp_send_raw_key(int pressed, unsigned char doom_key);

/**
 * @brief Copy latest 160x50 [char, rgb332] frame buffer (16,000 bytes).
 */
uint32_t doom_esp_get_frame(uint8_t *out_buf);

/**
 * @brief Copy latest real DOOM player HUD state.
 */
void doom_esp_get_hud(doom_hud_t *out_hud);

#ifdef __cplusplus
}
#endif
