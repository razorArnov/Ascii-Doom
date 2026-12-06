#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_err.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "nvs_flash.h"

#include "i2c.h"
#include "io_extension.h"
#include "rgb_lcd_port.h"
#include "gt911.h"

#include "audio_sfx.h"
#include "doom_esp32.h"
#include "touch_gamepad.h"
#include "web_server.h"

static const char *TAG = "app_main";

void app_main(void)
{
    esp_err_t ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ret = nvs_flash_init();
    }
    ESP_ERROR_CHECK(ret);

    DEV_I2C_Init();
    IO_EXTENSION_Init();
    waveshare_rgb_lcd_bl_off();

    touch_gt911_init(DEV_I2C_Get_Bus_Device());
    waveshare_esp32_s3_rgb_lcd_init();

    if (audio_sfx_init() != ESP_OK) {
        ESP_LOGW(TAG, "Audio SFX disabled (ES8389 unavailable)");
    }

    ESP_ERROR_CHECK(web_server_start());
    ESP_ERROR_CHECK(touch_gamepad_start());

    IO_EXTENSION_Pwm_Output(100);
    waveshare_rgb_lcd_bl_on();

    ESP_LOGI(TAG, "Free internal RAM before DOOM: %u bytes",
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));

    ESP_ERROR_CHECK(doom_esp_start());

    audio_sfx_play(AUDIO_SFX_PICKUP);
    ESP_LOGI(TAG, "DOOM-ASCII ready! Connect Wi-Fi to '%s' -> http://192.168.4.1",
             DOOM_WIFI_SSID);
}
