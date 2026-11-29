idf_component_register(
    SRCS "app_main.c" "ui.c" "render.c" "network.c" "time_sync.c" "web_ui.c" "radio.c" "radio_catalog.c" "radio_hls.c" "radio_store.c" "music.c" "chime.c" "chime_schedule.c" "local_tts.c"
         "alarm_schedule.c" "alarm_store.c" "alarm_sound.c" "album.c" "album_web.c"
         "music_files.c" "music_web.c"
         "vendor/qrcodegen.c"
         "board/board.c" "board/audio.c" "board/sd_card.c" "board/esp_lcd_panel_gc9301.c"
         "voice/binding.cc" "voice/audio_service.cc" "voice/voice.cc" "voice/device_tools.cc"
         "voice/protocol/protocol.cc" "voice/protocol/mqtt_protocol.cc" "voice/protocol/websocket_protocol.cc"
    INCLUDE_DIRS "." "board" "voice"
    PRIV_REQUIRES esp_driver_gpio esp_driver_ledc esp_driver_spi esp_lcd
                  esp_hw_support esp_timer esp_adc nvs_flash esp_wifi esp_event esp_netif esp_http_server
                  esp_http_client esp_driver_i2c esp_driver_i2s esp_driver_usb_serial_jtag esp_rom esp_app_format
                  app_update spi_flash esp_partition efuse esp_security mbedtls json fatfs esp_driver_sdmmc sdmmc
    EMBED_FILES "assets/alpine.rgb565" "assets/calendula.rgb565" "assets/orbit.rgb565"
                "assets/caption_font.bin" "assets/chime_audio.bin" "web/album.html" "web/album.js" "vendor/gifuct.js"
                "web/config.css" "web/config.js" "web/music.js"
)
idf_build_get_property(build_dir BUILD_DIR)
idf_build_get_property(python PYTHON)
set(tts_dir "${build_dir}/tts-xiaole")
set(tts_prepare "${PROJECT_DIR}/tools/prepare_tts.py")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${tts_prepare}")
execute_process(COMMAND "${python}" "${tts_prepare}" "${tts_dir}" RESULT_VARIABLE tts_result)
if(NOT tts_result EQUAL 0)
    message(FATAL_ERROR "Could not prepare Xiaole ESP-TTS for ESP32-S3")
endif()
target_include_directories(${COMPONENT_LIB} PRIVATE "${tts_dir}")
target_link_libraries(${COMPONENT_LIB} PRIVATE
    "${tts_dir}/libesp_tts_chinese.a" "${tts_dir}/libvoice_set_xiaole.a")

target_compile_features(${COMPONENT_LIB} PRIVATE cxx_std_23)
if(CONFIG_JC02_DEBUG_KEYS)
    target_sources(${COMPONENT_LIB} PRIVATE "debug_keys.c")
endif()
