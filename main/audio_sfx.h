#pragma once

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    AUDIO_SFX_UI_CLICK = 0,
    AUDIO_SFX_SHOT,
    AUDIO_SFX_HIT,
    AUDIO_SFX_KILL,
    AUDIO_SFX_DAMAGE,
    AUDIO_SFX_DOOR,
    AUDIO_SFX_PICKUP,
    AUDIO_SFX_VICTORY,
} audio_sfx_id_t;

/**
 * @brief Initialize ES8389 codec over I2C + I2S1, enable onboard speaker PA,
 *        and start the real-time PCM synthesizer mixer task.
 */
esp_err_t audio_sfx_init(void);

/**
 * @brief Trigger a math-synthesized sound effect asynchronously (non-blocking).
 */
void audio_sfx_play(audio_sfx_id_t sfx);

#ifdef __cplusplus
}
#endif
