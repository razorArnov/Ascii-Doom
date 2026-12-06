#include <stdio.h>
#include <string.h>

#include "doomtype.h"
#include "i_sound.h"
#include "w_wad.h"
#include "z_zone.h"

void doom_idf_snd_lock(void);
void doom_idf_snd_unlock(void);

#define ESP_SFX_CHANNELS 8

typedef struct {
    bool active;
    const uint8_t *pcm;
    uint32_t length;
    uint32_t pos_fp;
    uint32_t step_fp;
    int32_t left_gain;
    int32_t right_gain;
} esp_sfx_chan_t;

static esp_sfx_chan_t s_chans[ESP_SFX_CHANNELS];
static bool s_use_prefix = true;
static uint32_t s_out_rate = 16000;

static int esp_get_sfx_lumpnum(sfxinfo_t *sfx)
{
    char namebuf[16];
    if (sfx->link != NULL) {
        sfx = sfx->link;
    }
    if (s_use_prefix) {
        snprintf(namebuf, sizeof(namebuf), "ds%s", sfx->name);
    } else {
        snprintf(namebuf, sizeof(namebuf), "%s", sfx->name);
    }
    return W_CheckNumForName(namebuf);
}

static bool esp_sound_init(bool use_sfx_prefix)
{
    s_use_prefix = use_sfx_prefix;
    memset(s_chans, 0, sizeof(s_chans));
    return true;
}

static void esp_sound_shutdown(void)
{
    doom_idf_snd_lock();
    memset(s_chans, 0, sizeof(s_chans));
    doom_idf_snd_unlock();
}

static void calc_stereo_gains(int vol, int sep, int32_t *out_l, int32_t *out_r)
{
    int32_t left = (vol * (255 - sep)) / 128;
    int32_t right = (vol * sep) / 128;
    if (left > 127) left = 127;
    if (right > 127) right = 127;
    *out_l = left;
    *out_r = right;
}

static void esp_update_sound_params(int channel, int vol, int sep)
{
    if (channel < 0 || channel >= ESP_SFX_CHANNELS) return;
    int32_t lg, rg;
    calc_stereo_gains(vol, sep, &lg, &rg);
    doom_idf_snd_lock();
    s_chans[channel].left_gain = lg;
    s_chans[channel].right_gain = rg;
    doom_idf_snd_unlock();
}

static int esp_start_sound(sfxinfo_t *sfxinfo, int channel, int vol, int sep)
{
    if (channel < 0 || channel >= ESP_SFX_CHANNELS || !sfxinfo) return -1;
    if (sfxinfo->lumpnum < 0) return -1;

    int lump_len = W_LumpLength(sfxinfo->lumpnum);
    if (lump_len <= 8) return -1;

    const uint8_t *data = (const uint8_t *)W_CacheLumpNum(sfxinfo->lumpnum, PU_STATIC);
    if (!data) return -1;

    uint16_t fmt = (uint16_t)data[0] | ((uint16_t)data[1] << 8);
    if (fmt != 3) return -1;

    uint16_t srate = (uint16_t)data[2] | ((uint16_t)data[3] << 8);
    uint32_t nsamples = (uint32_t)data[4] | ((uint32_t)data[5] << 8) |
                        ((uint32_t)data[6] << 16) | ((uint32_t)data[7] << 24);
    if (srate == 0) srate = 11025;
    if (nsamples > (uint32_t)(lump_len - 8)) {
        nsamples = (uint32_t)(lump_len - 8);
    }
    if (nsamples == 0) return -1;

    int32_t lg, rg;
    calc_stereo_gains(vol, sep, &lg, &rg);
    uint32_t step_fp = (uint32_t)(((uint64_t)srate << 16) / (s_out_rate ? s_out_rate : 16000));

    doom_idf_snd_lock();
    s_chans[channel].pcm = data + 8;
    s_chans[channel].length = nsamples;
    s_chans[channel].pos_fp = 0;
    s_chans[channel].step_fp = step_fp;
    s_chans[channel].left_gain = lg;
    s_chans[channel].right_gain = rg;
    s_chans[channel].active = true;
    doom_idf_snd_unlock();

    return channel;
}

static void esp_stop_sound(int channel)
{
    if (channel < 0 || channel >= ESP_SFX_CHANNELS) return;
    doom_idf_snd_lock();
    s_chans[channel].active = false;
    doom_idf_snd_unlock();
}

static bool esp_sound_is_playing(int channel)
{
    if (channel < 0 || channel >= ESP_SFX_CHANNELS) return false;
    doom_idf_snd_lock();
    bool active = s_chans[channel].active;
    doom_idf_snd_unlock();
    return active;
}

static void esp_sound_update(void) {}

static void esp_cache_sounds(sfxinfo_t *sounds, int num_sounds)
{
    (void)sounds;
    (void)num_sounds;
}

int doom_esp_sound_mix(int16_t *out_stereo, int frames, int out_sample_rate)
{
    s_out_rate = (uint32_t)out_sample_rate;
    int any = 0;

    doom_idf_snd_lock();
    for (int i = 0; i < ESP_SFX_CHANNELS; i++) {
        if (s_chans[i].active) {
            any = 1;
            break;
        }
    }
    if (!any) {
        doom_idf_snd_unlock();
        return 0;
    }

    for (int f = 0; f < frames; f++) {
        int32_t acc_l = 0;
        int32_t acc_r = 0;

        for (int c = 0; c < ESP_SFX_CHANNELS; c++) {
            esp_sfx_chan_t *ch = &s_chans[c];
            if (!ch->active) continue;

            uint32_t idx = ch->pos_fp >> 16;
            if (idx >= ch->length) {
                ch->active = false;
                continue;
            }

            int32_t s = (int32_t)ch->pcm[idx] - 128;
            acc_l += s * ch->left_gain;
            acc_r += s * ch->right_gain;

            ch->pos_fp += ch->step_fp;
            if ((ch->pos_fp >> 16) >= ch->length) {
                ch->active = false;
            }
        }

        acc_l *= 2;
        acc_r *= 2;
        if (acc_l > 32767) acc_l = 32767;
        if (acc_l < -32768) acc_l = -32768;
        if (acc_r > 32767) acc_r = 32767;
        if (acc_r < -32768) acc_r = -32768;

        out_stereo[f * 2 + 0] = (int16_t)acc_l;
        out_stereo[f * 2 + 1] = (int16_t)acc_r;
    }
    doom_idf_snd_unlock();
    return 1;
}

static snddevice_t esp_sound_devices[] = {
    SNDDEVICE_SB,
    SNDDEVICE_PAS,
    SNDDEVICE_GUS,
    SNDDEVICE_WAVEBLASTER,
    SNDDEVICE_SOUNDCANVAS,
    SNDDEVICE_AWE32,
};

sound_module_t sound_esp_module = {
    esp_sound_devices,
    arrlen(esp_sound_devices),
    esp_sound_init,
    esp_sound_shutdown,
    esp_get_sfx_lumpnum,
    esp_sound_update,
    esp_update_sound_params,
    esp_start_sound,
    esp_stop_sound,
    esp_sound_is_playing,
    esp_cache_sounds,
};
