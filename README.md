# ESP32-S3 DOOM-ASCII

DOOM (`doomgeneric`) running on a **Waveshare ESP32-S3-Touch-LCD-7C** using ESP-IDF v5.5 and `doom1.wad` in 16 MB PSRAM.

## Overview

- **Display (Browser):** Streams `160x50` color ASCII frames over WebSocket (`/ws`) at ~30 FPS to a fullscreen web client.
- **Controller & HUD (7" LCD):** `800x480` RGB565 interface with 4-way movement arrows, strafe buttons, live `HP`/`ARMOR`/`AMMO`/`KILLS`, DOOM status face, `MENU`/`OK`, and circular `FIRE` / `USE` buttons over GT911 touch.
- **Audio:** 16 kHz stereo WAD sound effects and SFX mixing over I2S1 to the onboard ES8389 codec.

## Layout

- `main/main.c` - Hardware init and task startup
- `main/touch_gamepad.c` - Touch polling, button layout, and LCD HUD rendering
- `main/web_server.c` & `main/index.html` - Wi-Fi AP/STA server, WebSocket frame streamer, and browser viewer
- `main/audio_sfx.c` - I2S1 / ES8389 audio output
- `components/doomgeneric` - DOOM engine, PSRAM WAD loader, and sound/video/input bindings

## Wi-Fi Configuration (Optional)

By default, the board creates an open access point named `ESP32-DOOM` at `http://192.168.4.1/`.

To also connect to a local router:

```bash
cp main/wifi_secrets.example.h main/wifi_secrets.h
```

Edit `main/wifi_secrets.h` with your `DOOM_STA_SSID` and `DOOM_STA_PASS` (`wifi_secrets.h` is ignored by git).

## Build and Flash

```bash
idf.py build
idf.py -p /dev/cu.usbmodem14101 flash monitor
```

This flashes the bootloader, partition table, firmware, and `doom1.wad` at `0x410000`.

## Controls

- **Touchscreen:** Arrows move/turn, `STR <` / `> STR` strafe, `FIRE` shoots, `USE` opens doors/switches, `MENU` opens menu, `OK` confirms.
- **Keyboard (Browser):** `W/S` move, `A/D` turn, `Q/E` strafe, `Space` fire, `F` use, `1-7` weapons, `Tab` automap, `Enter` / `Esc` menu.
