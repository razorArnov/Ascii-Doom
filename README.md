# ESP32-S3 DOOM-ASCII

Real **DOOM (`doomgeneric`)** ported to **ESP-IDF (v5.5)** for the **Waveshare ESP32-S3-Touch-LCD-7C**, running shareware **`doom1.wad`** directly out of 16 MB OPI PSRAM with dual-screen control:

1. **Web Browser Main Screen (`Core 0`):** Hosts an open SoftAP (`ESP32-DOOM` at `http://192.168.4.1/`) plus optional router STA mode, streaming `160x50` `[char, rgb332]` binary frames at ~30 FPS over `/ws` to a full-screen Color/Green/Amber ASCII viewer with keyboard controls.
2. **7" Touchscreen Controller & HUD (`Core 1`):** `800x480` RGB565 double-buffered UI featuring 4-way arrow buttons, `STR <` / `> STR` strafe, `HP`/`ARMOR`/`AMMO`/`KILLS`, real-time DOOM Marine face (`STF...`), `MENU`/`OK`, and circular `FIRE` / `USE` buttons polled at `10 ms` over GT911 (`I2C0`) independently of LCD VSYNC.
3. **Speaker Audio (`Core 0`):** Mixes 8-channel DOOM WAD sound effects (`i_sound_esp.c`) and synthesized SFX (`audio_sfx.c`) over `I2S1` to the onboard ES8389 codec at `16 kHz` stereo.

## Optional Router Wi-Fi Config

Copy [main/wifi_secrets.example.h](main/wifi_secrets.example.h) to `main/wifi_secrets.h` (git-ignored) and set `DOOM_STA_SSID` / `DOOM_STA_PASS` if you also want the board to join your router alongside the `ESP32-DOOM` SoftAP.

## Build & Flash

```bash
# Source your ESP-IDF environment first:
# source ~/esp/esp-idf/export.sh
idf.py build
idf.py -p /dev/cu.usbmodem14101 flash monitor
```

Flashes bootloader, partition table, `esp32_ascii_doom.bin`, and `doom1.wad` (`0x410000`).

1. Connect to **`ESP32-DOOM`** (`http://192.168.4.1/`) or the board's router IP shown in serial logs.
2. Tap **`OK`** (`ENTER`) on the 7" touchscreen to start, or use **`W/S/A/D/Q/E/Space/F/Enter/Esc/1-7/Tab`** in the browser.
