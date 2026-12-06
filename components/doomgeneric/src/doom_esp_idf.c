#include "doom_esp32.h"

#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/portmacro.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "esp_err.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_partition.h"
#include "esp_timer.h"

static const char *TAG = "doom_idf";

/* Implemented in doom_esp32_port.c (Doom ABI side) */
void doom_esp_run_main(void);
void doom_esp_set_wad_ready(uint8_t ready);

static portMUX_TYPE s_port_mux = portMUX_INITIALIZER_UNLOCKED;
static StaticSemaphore_t s_snd_mutex_buf;
static SemaphoreHandle_t s_snd_mutex = NULL;

static uint8_t *s_wad_buf = NULL;
static size_t s_wad_len = 0;
static bool s_wad_probed = false;

void doom_idf_port_lock(void)   { portENTER_CRITICAL(&s_port_mux); }
void doom_idf_port_unlock(void) { portEXIT_CRITICAL(&s_port_mux); }
void doom_idf_snd_lock(void)
{
    if (!s_snd_mutex) {
        portENTER_CRITICAL(&s_port_mux);
        if (!s_snd_mutex) {
            s_snd_mutex = xSemaphoreCreateMutexStatic(&s_snd_mutex_buf);
        }
        portEXIT_CRITICAL(&s_port_mux);
    }
    xSemaphoreTake(s_snd_mutex, portMAX_DELAY);
}
void doom_idf_snd_unlock(void)
{
    if (s_snd_mutex) xSemaphoreGive(s_snd_mutex);
}

void doom_idf_sleep_ms(uint32_t ms)
{
    if (ms == 0) {
        taskYIELD();
    } else {
        vTaskDelay(pdMS_TO_TICKS(ms));
    }
}

uint32_t doom_idf_get_ticks_ms(void)
{
    return (uint32_t)(esp_timer_get_time() / 1000ULL);
}

void doom_idf_log_info(const char *msg)
{
    ESP_LOGI(TAG, "%s", msg ? msg : "");
}

uint8_t *doom_idf_get_wad_buf(size_t *out_len)
{
    if (!s_wad_probed) {
        s_wad_probed = true;
        const esp_partition_t *part = esp_partition_find_first(
            ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_ANY, "wad");
        if (!part) {
            ESP_LOGE(TAG, "Partition 'wad' not found");
            goto done;
        }
        typedef struct {
            char id[4];
            int32_t numlumps;
            int32_t infotableofs;
        } wad_hdr_t;
        wad_hdr_t hdr;
        if (esp_partition_read(part, 0, &hdr, sizeof(hdr)) != ESP_OK) {
            ESP_LOGE(TAG, "Failed to read WAD header");
            goto done;
        }
        if (memcmp(hdr.id, "IWAD", 4) != 0 && memcmp(hdr.id, "PWAD", 4) != 0) {
            ESP_LOGE(TAG, "Invalid WAD magic in 'wad' partition");
            goto done;
        }
        size_t total_len = (size_t)hdr.infotableofs + (size_t)hdr.numlumps * 16U;
        if (total_len == 0 || total_len > part->size) {
            ESP_LOGE(TAG, "Invalid WAD size %u", (unsigned)total_len);
            goto done;
        }
        s_wad_buf = heap_caps_malloc(total_len, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (!s_wad_buf) {
            ESP_LOGE(TAG, "Failed to allocate %u bytes PSRAM for WAD", (unsigned)total_len);
            goto done;
        }
        if (esp_partition_read(part, 0, s_wad_buf, total_len) != ESP_OK) {
            ESP_LOGE(TAG, "Failed to read WAD into PSRAM");
            free(s_wad_buf);
            s_wad_buf = NULL;
            goto done;
        }
        s_wad_len = total_len;
        ESP_LOGI(TAG, "Loaded WAD into PSRAM (%u bytes, %ld lumps)",
                 (unsigned)s_wad_len, (long)hdr.numlumps);
    }

done:
    if (out_len) *out_len = s_wad_len;
    return s_wad_buf;
}

static void doom_task(void *arg)
{
    (void)arg;
    ESP_LOGI(TAG, "Starting real DOOM (doomgeneric) on Core %d", xPortGetCoreID());
    doom_esp_run_main();
    vTaskDelete(NULL);
}

int doom_esp_start(void)
{
    size_t wad_len = 0;
    if (!doom_idf_get_wad_buf(&wad_len) || wad_len == 0) {
        doom_esp_set_wad_ready(0);
        return ESP_ERR_NOT_FOUND;
    }
    doom_esp_set_wad_ready(1);

    BaseType_t ok = xTaskCreatePinnedToCore(
        doom_task,
        "doomgeneric",
        16384,
        NULL,
        5,
        NULL,
        1 /* Core 1 */
    );
    return (ok == pdPASS) ? ESP_OK : ESP_ERR_NO_MEM;
}
