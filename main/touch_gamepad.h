#pragma once

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Start the 7C Touchscreen Gamepad & HUD task.
 *        Requires RGB LCD and GT911 touch controller to be initialized first.
 */
esp_err_t touch_gamepad_start(void);

#ifdef __cplusplus
}
#endif
