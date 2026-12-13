if(CONFIG_BT_BLUEDROID_ENABLED)
    set(RADIO_SOURCES "cx_ble_bluedroid.c" "map_ble_bluedroid.c")
else()
    set(RADIO_SOURCES "cx_ble.c" "map_ble.c")
endif()
# Personal media override: boot_animation_frames.local.bin is git-ignored.
# When present it is embedded instead of the public default (the copy keeps
# the default file name, so firmware symbols do not change).
set(EMBEDDED_MEDIA)
foreach(media boot_animation_frames.bin)
    string(REGEX REPLACE "\\.(bin|pcm)$" ".local.\\1" local_media "${media}")
    if(EXISTS "${CMAKE_CURRENT_LIST_DIR}/${local_media}")
        message(STATUS "Embedding personal override ${local_media}")
        configure_file("${CMAKE_CURRENT_LIST_DIR}/${local_media}" "${CMAKE_CURRENT_BINARY_DIR}/override/${media}" COPYONLY)
        list(APPEND EMBEDDED_MEDIA "${CMAKE_CURRENT_BINARY_DIR}/override/${media}")
    else()
        list(APPEND EMBEDDED_MEDIA "${media}")
    endif()
endforeach()

idf_component_register(SRCS "device_state.c" "device_services.c" "screen_care.c" "main.c" "dashboard_ui.c" "boot_animation.c" "pixel_home.c" "pixel_mini_car.c" "pixel_backgrounds.c" "clock_sync.c" "ui_fonts.c" "fonts/mini_ui_cjk_12.c" "fonts/mini_ui_cjk_14.c" "fonts/mini_ui_cjk_16.c" "fonts/mini_ui_cjk_18.c" "fonts/mini_ui_cjk_20.c" "fonts/mini_ui_cjk_24.c" "fonts/mini_ui_cjk_26.c" ${RADIO_SOURCES} "obd.c" "obd_adapter.c" "obd_session.c" "obd_transport.c" "telemetry.c" "display_setup.c" "panel_start.c" "settings_ui.c" "wifi_manager.c" "keypad.c" "accel_timer.c" "accel_records.c" "accel_ui.c" "maze_logic.c" "maze_ui.c" "tilt_sensor.c" INCLUDE_DIRS "." EMBED_FILES ${EMBEDDED_MEDIA} REQUIRES espressif__esp_lcd_co5300 espressif__esp_lcd_panel_io_additions espressif__zlib waveshare__esp32_s3_touch_amoled_1_75c espressif__esp_codec_dev esp_driver_gpio esp_driver_i2c bt nvs_flash esp_timer esp_wifi esp_event esp_netif esp_lcd esp_http_client esp-tls json espressif__esp_lvgl_adapter)

target_sources(${COMPONENT_LIB} PRIVATE "fuel_calibration.c" "fuel_tracker.c")

if(OBD_DESK_BENCH)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE OBD_DESK_BENCH=1)
endif()
