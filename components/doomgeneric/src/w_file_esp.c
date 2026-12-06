#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "w_file.h"
#include "z_zone.h"

uint8_t *doom_idf_get_wad_buf(size_t *out_len);

bool W_ESP_IsAvailableForPath(const char *path)
{
    if (!path) return false;
    const char *base = strrchr(path, '/');
    base = base ? base + 1 : path;
    if (strcasecmp(base, "doom1.wad") != 0 && strcasecmp(base, "doom.wad") != 0) {
        return false;
    }
    size_t len = 0;
    return (doom_idf_get_wad_buf(&len) != NULL && len > 0);
}

typedef struct {
    wad_file_t wad;
} esp_wad_file_t;

extern wad_file_class_t esp_wad_file;

static wad_file_t *W_ESP_OpenFile(char *path)
{
    if (!W_ESP_IsAvailableForPath(path)) {
        return NULL;
    }
    size_t len = 0;
    uint8_t *buf = doom_idf_get_wad_buf(&len);
    esp_wad_file_t *res = Z_Malloc(sizeof(esp_wad_file_t), PU_STATIC, 0);
    res->wad.file_class = &esp_wad_file;
    res->wad.mapped = buf;
    res->wad.length = (unsigned int)len;
    return &res->wad;
}

static void W_ESP_CloseFile(wad_file_t *wad)
{
    Z_Free(wad);
}

static size_t W_ESP_Read(wad_file_t *wad, unsigned int offset, void *buffer, size_t buffer_len)
{
    size_t len = 0;
    uint8_t *buf = doom_idf_get_wad_buf(&len);
    if (!buf || offset >= len) return 0;
    size_t avail = len - offset;
    size_t to_copy = (buffer_len < avail) ? buffer_len : avail;
    memcpy(buffer, buf + offset, to_copy);
    return to_copy;
}

wad_file_class_t esp_wad_file = {
    W_ESP_OpenFile,
    W_ESP_CloseFile,
    W_ESP_Read,
};
