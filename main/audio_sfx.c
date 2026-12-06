#include "audio_sfx.h"

#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "driver/i2s_std.h"
#include "esp_codec_dev.h"
#include "esp_codec_dev_defaults.h"
#include "esp_log.h"
#include "i2c.h"
#include "io_extension.h"

static const char *TAG = "audio_sfx";

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

/* Waveshare ESP32-S3-Touch-LCD-7C ES8389 I2S1 Pin Definitions */
#define AUDIO_I2S_PORT      I2S_NUM_1
#define AUDIO_I2S_MCLK      GPIO_NUM_6
#define AUDIO_I2S_BCLK      GPIO_NUM_44
#define AUDIO_I2S_LRCLK     GPIO_NUM_16
#define AUDIO_I2S_DOUT      GPIO_NUM_15
#define AUDIO_I2S_DIN       GPIO_NUM_43

#define AUDIO_SAMPLE_RATE   16000
#define AUDIO_CHUNK_FRAMES  256
#define AUDIO_MAX_VOICES    6
#define AUDIO_SFX_QUEUE_LEN 16

typedef struct {
    bool active;
    audio_sfx_id_t id;
    uint32_t sample_idx;
    uint32_t total_samples;
    float phase;
    uint32_t lfsr;
} synth_voice_t;

static esp_codec_dev_handle_t s_play_dev = NULL;
static QueueHandle_t s_sfx_queue = NULL;
static synth_voice_t s_voices[AUDIO_MAX_VOICES];

static inline float next_noise(uint32_t *lfsr)
{
    uint32_t x = *lfsr;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    *lfsr = x ? x : 0xACE1U;
    return ((float)(int32_t)(x & 0xFFFF) / 32768.0f) - 1.0f;
}

static uint32_t sfx_duration_samples(audio_sfx_id_t id)
{
    switch (id) {
    case AUDIO_SFX_UI_CLICK: return (AUDIO_SAMPLE_RATE * 32) / 1000;
    case AUDIO_SFX_SHOT:     return (AUDIO_SAMPLE_RATE * 260) / 1000;
    case AUDIO_SFX_HIT:      return (AUDIO_SAMPLE_RATE * 120) / 1000;
    case AUDIO_SFX_KILL:     return (AUDIO_SAMPLE_RATE * 340) / 1000;
    case AUDIO_SFX_DAMAGE:   return (AUDIO_SAMPLE_RATE * 220) / 1000;
    case AUDIO_SFX_DOOR:     return (AUDIO_SAMPLE_RATE * 280) / 1000;
    case AUDIO_SFX_PICKUP:   return (AUDIO_SAMPLE_RATE * 190) / 1000;
    case AUDIO_SFX_VICTORY:  return (AUDIO_SAMPLE_RATE * 520) / 1000;
    default:                 return (AUDIO_SAMPLE_RATE * 80) / 1000;
    }
}

static void spawn_voice(audio_sfx_id_t id)
{
    int slot = -1;
    uint32_t oldest_idx = 0;
    for (int i = 0; i < AUDIO_MAX_VOICES; i++) {
        if (!s_voices[i].active) {
            slot = i;
            break;
        }
        if (s_voices[i].sample_idx >= oldest_idx) {
            oldest_idx = s_voices[i].sample_idx;
            slot = i;
        }
    }
    if (slot < 0) slot = 0;

    s_voices[slot] = (synth_voice_t){
        .active = true,
        .id = id,
        .sample_idx = 0,
        .total_samples = sfx_duration_samples(id),
        .phase = 0.0f,
        .lfsr = 0x13579BDFU ^ (uint32_t)(slot * 997 + id * 131),
    };
}

static float eval_voice_sample(synth_voice_t *v)
{
    float t = (float)v->sample_idx / (float)v->total_samples;
    float env = 1.0f - t;
    float out = 0.0f;

    switch (v->id) {
    case AUDIO_SFX_UI_CLICK: {
        float freq = 1150.0f - 450.0f * t;
        v->phase += (2.0f * (float)M_PI * freq) / AUDIO_SAMPLE_RATE;
        out = sinf(v->phase) * (env * env) * 0.35f;
        break;
    }
    case AUDIO_SFX_SHOT: {
        float boom_freq = 175.0f * (1.0f - 0.78f * t) + 38.0f;
        v->phase += (2.0f * (float)M_PI * boom_freq) / AUDIO_SAMPLE_RATE;
        float punch = sinf(v->phase) * powf(env, 1.5f);
        float noise = next_noise(&v->lfsr) * powf(env, 1.15f);
        out = (punch * 0.55f + noise * 0.70f);
        break;
    }
    case AUDIO_SFX_HIT: {
        float freq = 640.0f - 420.0f * t;
        v->phase += (2.0f * (float)M_PI * freq) / AUDIO_SAMPLE_RATE;
        float sq = (sinf(v->phase) >= 0.0f) ? 1.0f : -1.0f;
        float grit = next_noise(&v->lfsr) * 0.35f;
        out = (sq * 0.45f + grit) * env * 0.55f;
        break;
    }
    case AUDIO_SFX_KILL: {
        float freq = 145.0f - 95.0f * t;
        v->phase += (2.0f * (float)M_PI * freq) / AUDIO_SAMPLE_RATE;
        float saw = (fmodf(v->phase / (2.0f * (float)M_PI), 1.0f) * 2.0f) - 1.0f;
        float noise = next_noise(&v->lfsr) * 0.28f;
        out = (saw * 0.65f + noise) * env * 0.65f;
        break;
    }
    case AUDIO_SFX_DAMAGE: {
        float freq = 210.0f - 135.0f * t;
        v->phase += (2.0f * (float)M_PI * freq) / AUDIO_SAMPLE_RATE;
        float buzz = (sinf(v->phase) >= 0.0f) ? 0.8f : -0.8f;
        float thud = next_noise(&v->lfsr) * 0.45f;
        out = (buzz + thud) * powf(env, 0.8f) * 0.60f;
        break;
    }
    case AUDIO_SFX_DOOR: {
        float freq = 85.0f + 55.0f * sinf(t * (float)M_PI);
        v->phase += (2.0f * (float)M_PI * freq) / AUDIO_SAMPLE_RATE;
        float hum = sinf(v->phase) * 0.40f;
        float hiss = next_noise(&v->lfsr) * 0.25f * sinf(t * (float)M_PI);
        out = (hum + hiss) * 0.65f;
        break;
    }
    case AUDIO_SFX_PICKUP: {
        float freq = (t < 0.33f) ? 523.25f : ((t < 0.66f) ? 659.25f : 1046.50f);
        v->phase += (2.0f * (float)M_PI * freq) / AUDIO_SAMPLE_RATE;
        float tone = sinf(v->phase) * 0.6f + ((sinf(v->phase) >= 0.0f) ? 0.2f : -0.2f);
        out = tone * env * 0.45f;
        break;
    }
    case AUDIO_SFX_VICTORY: {
        static const float notes[4] = {523.25f, 659.25f, 783.99f, 1046.50f};
        int idx = (int)(t * 4.0f);
        if (idx > 3) idx = 3;
        v->phase += (2.0f * (float)M_PI * notes[idx]) / AUDIO_SAMPLE_RATE;
        float tone = sinf(v->phase) * 0.65f + ((sinf(v->phase) >= 0.0f) ? 0.2f : -0.2f);
        out = tone * (1.0f - 0.5f * t) * 0.50f;
        break;
    }
    }

    v->sample_idx++;
    if (v->sample_idx >= v->total_samples) {
        v->active = false;
    }
    return out;
}

extern int doom_esp_sound_mix(int16_t *out_stereo, int frames, int out_sample_rate);

static void audio_sfx_task(void *arg)
{
    (void)arg;
    static int16_t pcm_stereo[AUDIO_CHUNK_FRAMES * 2];

    ESP_LOGI(TAG, "Audio SFX synth+DMX task started on Core %d", xPortGetCoreID());

    while (1) {
        audio_sfx_id_t req;
        while (xQueueReceive(s_sfx_queue, &req, 0) == pdTRUE) {
            spawn_voice(req);
        }

        memset(pcm_stereo, 0, sizeof(pcm_stereo));
        bool any_doom = doom_esp_sound_mix(pcm_stereo, AUDIO_CHUNK_FRAMES, AUDIO_SAMPLE_RATE);

        bool any_synth = false;
        for (int i = 0; i < AUDIO_MAX_VOICES; i++) {
            if (s_voices[i].active) {
                any_synth = true;
                break;
            }
        }

        if (any_synth) {
            for (int s = 0; s < AUDIO_CHUNK_FRAMES; s++) {
                float mix = 0.0f;
                for (int v = 0; v < AUDIO_MAX_VOICES; v++) {
                    if (s_voices[v].active) {
                        mix += eval_voice_sample(&s_voices[v]);
                    }
                }
                int32_t l = (int32_t)pcm_stereo[s * 2 + 0] + (int32_t)(mix * 28000.0f);
                int32_t r = (int32_t)pcm_stereo[s * 2 + 1] + (int32_t)(mix * 28000.0f);
                if (l > 32767) l = 32767;
                if (l < -32768) l = -32768;
                if (r > 32767) r = 32767;
                if (r < -32768) r = -32768;
                pcm_stereo[s * 2 + 0] = (int16_t)l;
                pcm_stereo[s * 2 + 1] = (int16_t)r;
            }
        }

        if (s_play_dev) {
            esp_codec_dev_write(s_play_dev, pcm_stereo, sizeof(pcm_stereo));
        } else if (!any_doom && !any_synth) {
            vTaskDelay(pdMS_TO_TICKS(16));
        }
    }
}

esp_err_t audio_sfx_init(void)
{
    s_sfx_queue = xQueueCreate(AUDIO_SFX_QUEUE_LEN, sizeof(audio_sfx_id_t));
    if (!s_sfx_queue) {
        return ESP_ERR_NO_MEM;
    }

    /* Enable speaker power amplifier via CH32V003 IO_EXTENSION IO3 */
    IO_EXTENSION_Output(IO_EXTENSION_IO_3, 1);

    /* Configure I2S1 TX channel for ES8389 */
    i2s_chan_handle_t tx_chan = NULL;
    i2s_chan_config_t chan_cfg = I2S_CHANNEL_DEFAULT_CONFIG(AUDIO_I2S_PORT, I2S_ROLE_MASTER);
    chan_cfg.auto_clear = true;
    ESP_ERROR_CHECK(i2s_new_channel(&chan_cfg, &tx_chan, NULL));

    i2s_std_config_t std_cfg = {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(AUDIO_SAMPLE_RATE),
        .slot_cfg = I2S_STD_PHILIP_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO),
        .gpio_cfg = {
            .mclk = AUDIO_I2S_MCLK,
            .bclk = AUDIO_I2S_BCLK,
            .ws   = AUDIO_I2S_LRCLK,
            .dout = AUDIO_I2S_DOUT,
            .din  = I2S_GPIO_UNUSED,
            .invert_flags = {
                .mclk_inv = false,
                .bclk_inv = false,
                .ws_inv   = false,
            },
        },
    };
    ESP_ERROR_CHECK(i2s_channel_init_std_mode(tx_chan, &std_cfg));
    ESP_ERROR_CHECK(i2s_channel_enable(tx_chan));

    audio_codec_i2s_cfg_t i2s_cfg = {
        .port = AUDIO_I2S_PORT,
        .rx_handle = NULL,
        .tx_handle = tx_chan,
    };
    const audio_codec_data_if_t *data_if = audio_codec_new_i2s_data(&i2s_cfg);
    if (!data_if) {
        ESP_LOGE(TAG, "audio_codec_new_i2s_data failed");
        return ESP_FAIL;
    }

    const audio_codec_gpio_if_t *gpio_if = audio_codec_new_gpio();
    audio_codec_i2c_cfg_t i2c_cfg = {
        .port = EXAMPLE_I2C_MASTER_NUM,
        .addr = ES8389_CODEC_DEFAULT_ADDR,
        .bus_handle = DEV_I2C_Get_Bus_Device(),
    };
    const audio_codec_ctrl_if_t *ctrl_if = audio_codec_new_i2c_ctrl(&i2c_cfg);
    if (!ctrl_if) {
        ESP_LOGE(TAG, "audio_codec_new_i2c_ctrl failed");
        return ESP_FAIL;
    }

    esp_codec_dev_hw_gain_t hw_gain = {
        .pa_voltage = 5.0f,
        .codec_dac_voltage = 3.3f,
    };
    es8389_codec_cfg_t es8389_cfg = {
        .ctrl_if = ctrl_if,
        .gpio_if = gpio_if,
        .codec_mode = ESP_CODEC_DEV_WORK_MODE_DAC,
        .pa_pin = GPIO_NUM_NC,
        .pa_reverted = false,
        .master_mode = false,
        .use_mclk = true,
        .digital_mic = false,
        .invert_mclk = false,
        .invert_sclk = false,
        .hw_gain = hw_gain,
    };
    const audio_codec_if_t *codec_if = NULL;
    for (int retry = 0; retry < 3; retry++) {
        codec_if = es8389_codec_new(&es8389_cfg);
        if (codec_if) {
            break;
        }
        ESP_LOGW(TAG, "ES8389 init retry %d/3", retry + 1);
        vTaskDelay(pdMS_TO_TICKS(20));
    }
    if (!codec_if) {
        ESP_LOGW(TAG, "ES8389 codec init failed; continuing without physical audio");
        IO_EXTENSION_Output(IO_EXTENSION_IO_3, 0);
        return ESP_FAIL;
    }

    esp_codec_dev_cfg_t dev_cfg = {
        .dev_type = ESP_CODEC_DEV_TYPE_OUT,
        .codec_if = codec_if,
        .data_if = data_if,
    };
    s_play_dev = esp_codec_dev_new(&dev_cfg);
    if (!s_play_dev) {
        return ESP_FAIL;
    }

    esp_codec_dev_sample_info_t fs = {
        .sample_rate = AUDIO_SAMPLE_RATE,
        .channel = 2,
        .bits_per_sample = 16,
    };
    ESP_ERROR_CHECK(esp_codec_dev_open(s_play_dev, &fs));
    ESP_ERROR_CHECK(esp_codec_dev_set_out_vol(s_play_dev, 85));
    ESP_ERROR_CHECK(esp_codec_dev_set_out_mute(s_play_dev, false));

    BaseType_t ok = xTaskCreatePinnedToCore(
        audio_sfx_task,
        "audio_sfx",
        4096,
        NULL,
        4,
        NULL,
        0 /* Core 0 */
    );
    return (ok == pdPASS) ? ESP_OK : ESP_ERR_NO_MEM;
}

void audio_sfx_play(audio_sfx_id_t sfx)
{
    if (s_sfx_queue) {
        xQueueSend(s_sfx_queue, &sfx, 0);
    }
}
