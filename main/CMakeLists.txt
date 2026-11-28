idf_component_register(
    SRCS "app_main.c" "ui.c" "render.c" "network.c" "radio.c" "vendor/qrcodegen.c"
         "board/board.c" "board/esp_lcd_panel_gc9301.c"
    INCLUDE_DIRS "." "board"
    PRIV_REQUIRES esp_driver_gpio esp_driver_ledc esp_driver_spi esp_lcd
                  esp_hw_support esp_timer esp_adc nvs_flash esp_wifi esp_event esp_netif esp_http_server
                  esp_http_client esp_driver_i2c esp_driver_i2s
    EMBED_FILES "assets/alpine.rgb565" "assets/calendula.rgb565" "assets/orbit.rgb565"
)
