if(CONFIG_BT_BLUEDROID_ENABLED)
    set(RADIO_SOURCES "cx_ble_bluedroid.c" "map_ble_bluedroid.c")
else()
    set(RADIO_SOURCES "cx_ble.c" "map_ble.c")
endif()
# Personal media overrides: boot_animation_frames.local.bin and audio/<name>.local.pcm
# are git-ignored. When present they are embedded instead of the public defaults
# (the copy keeps the default file name, so firmware symbols do not change).
set(EMBEDDED_MEDIA)
foreach(media boot_animation_frames.bin audio/km_left.pcm audio/km_right.pcm audio/m500.pcm audio/m200.pcm
        audio/m100.pcm audio/m50.pcm audio/m10.pcm audio/left.pcm audio/right.pcm)
    string(REGEX REPLACE "\\.(bin|pcm)$" ".local.\\1" local_media "${media}")
    if(EXISTS "${CMAKE_CURRENT_LIST_DIR}/${local_media}")
        message(STATUS "Embedding personal override ${local_media}")
        configure_file("${CMAKE_CURRENT_LIST_DIR}/${local_media}" "${CMAKE_CURRENT_BINARY_DIR}/override/${media}" COPYONLY)
        list(APPEND EMBEDDED_MEDIA "${CMAKE_CURRENT_BINARY_DIR}/override/${media}")
    else()
        list(APPEND EMBEDDED_MEDIA "${media}")
    endif()
endforeach()

idf_component_register(SRCS "device_state.c" "device_services.c" "screen_care.c" "main.c" "dashboard_ui.c" "boot_animation.c" "pixel_home.c" "pixel_mini_car.c" "clock_sync.c" "ui_fonts.c" "fonts/mini_ui_cjk_12.c" "fonts/mini_ui_cjk_14.c" "fonts/mini_ui_cjk_16.c" "fonts/mini_ui_cjk_18.c" "fonts/mini_ui_cjk_20.c" "fonts/mini_ui_cjk_24.c" "fonts/mini_ui_cjk_26.c" "nav_ui.c" ${RADIO_SOURCES} "map_phone.c" "map_block_cache.c" "map_bank.c" "map_navigation.c" "nav_voice.c" "map_demo.c" "map_fix.c" "map_motion.c" "map_camera.c" "map_view.c" "map_ring.c" "map_frame.c" "map_engine.c" "map_heading.c" "map_imu.c" "map_radar.c" "map_match.c" "map_vector.c" "map_scale.c" "map_theme_default.c" "map_raster.c" "map_render.c" "map_tiles.c" "map_gzip.c" "obd.c" "obd_session.c" "obd_transport.c" "telemetry.c" "display_setup.c" "panel_start.c" "settings_ui.c" "wifi_manager.c" "keypad.c" INCLUDE_DIRS "." EMBED_FILES ${EMBEDDED_MEDIA} REQUIRES espressif__esp_lcd_co5300 espressif__esp_lcd_panel_io_additions espressif__zlib waveshare__esp32_s3_touch_amoled_1_75c espressif__esp_codec_dev esp_driver_gpio esp_driver_i2c bt nvs_flash esp_timer esp_wifi esp_event esp_netif esp_lcd esp_http_client esp-tls json espressif__esp_lvgl_adapter)

target_sources(${COMPONENT_LIB} PRIVATE "fuel_calibration.c")

if(OBD_DIRECT_MAP_TILES)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE OBD_DIRECT_MAP_TILES=1)
endif()

if(OBD_DESK_BENCH)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE OBD_DESK_BENCH=1)
endif()
