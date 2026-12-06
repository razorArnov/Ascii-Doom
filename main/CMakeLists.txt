idf_component_register(
    SRCS
        "main.c"
        "web_server.c"
        "touch_gamepad.c"
        "audio_sfx.c"
    INCLUDE_DIRS "."
    REQUIRES
        driver
        esp_wifi
        esp_netif
        esp_event
        esp_http_server
        nvs_flash
        esp_timer
        esp_lcd
        esp_codec_dev
        gpio
        i2c
        io_extension
        rgb_lcd_port
        touch
        doomgeneric
    EMBED_TXTFILES "index.html"
)
