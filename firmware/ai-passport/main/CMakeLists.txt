idf_component_register(
    SRCS "main.c"
         "badge_avatar.c"
         "badge_cards.c"
         "badge_study_data.c"
         "badge_config.c"
         "badge_ble.c"
         "badge_ble_prov.c"
         "badge_net.c"
         "badge_web.c"
         "badge_power.c"
         "badge_theme.c"
         "badge_ui.c"
         "badge_dnd.c"
         "badge_pomo.c"
         "badge_days.c"
         "badge_days_math.c"
         "badge_pages.c"
         "badge_weather_map.c"
         "demo_navigation.c"
         "ui_pixel.c"
         "ui_pixel_math.c"
         "demo_display.c"
         "demo_button.c"
         "demo_audio.c"
         "demo_battery.c"
         "demo_radio.c"
         "demo_wifi.c"
         "demo_ble.c"
         "demo_low_power.c"
    INCLUDE_DIRS "."
    REQUIRES bsp bt esp_event esp_hw_support esp_netif esp_timer esp_wifi nvs_flash
             esp_http_server esp_http_client json mbedtls espressif__esp_audio_codec
)

# 工牌资产生成物(tools/assets 管线输出):4 主题图像/字体子集。
# badge_tables.h 位于 assets/images,供 badge_ui.c 引用。
target_sources(${COMPONENT_LIB} PRIVATE
    "${CMAKE_CURRENT_LIST_DIR}/../assets/images/badge_dogs_t0.c"
    "${CMAKE_CURRENT_LIST_DIR}/../assets/images/badge_dogs_t1.c"
    "${CMAKE_CURRENT_LIST_DIR}/../assets/images/badge_dogs_t2.c"
    "${CMAKE_CURRENT_LIST_DIR}/../assets/images/badge_dogs_t3.c"
    "${CMAKE_CURRENT_LIST_DIR}/../assets/images/badge_statics_t0.c"
    "${CMAKE_CURRENT_LIST_DIR}/../assets/images/badge_statics_t1.c"
    "${CMAKE_CURRENT_LIST_DIR}/../assets/images/badge_statics_t2.c"
    "${CMAKE_CURRENT_LIST_DIR}/../assets/images/badge_statics_t3.c"
    "${CMAKE_CURRENT_LIST_DIR}/../assets/images/badge_tables.c"
    "${CMAKE_CURRENT_LIST_DIR}/../assets/images/badge_tomato.c"
    "${CMAKE_CURRENT_LIST_DIR}/../assets/fonts/app_font_14.c"
    "${CMAKE_CURRENT_LIST_DIR}/../assets/fonts/app_font_16.c"
    "${CMAKE_CURRENT_LIST_DIR}/../assets/fonts/app_font_22.c"
    "${CMAKE_CURRENT_LIST_DIR}/../assets/fonts/app_font_num_28.c"
    "${CMAKE_CURRENT_LIST_DIR}/../assets/fonts/dnd_font_64.c"
    "${CMAKE_CURRENT_LIST_DIR}/../assets/fonts/study_kai16.c"
    "${CMAKE_CURRENT_LIST_DIR}/../assets/fonts/study_kai20.c"
    "${CMAKE_CURRENT_LIST_DIR}/../assets/fonts/study_kai26.c"
    "${CMAKE_CURRENT_LIST_DIR}/../assets/fonts/study_hei16.c"
    "${CMAKE_CURRENT_LIST_DIR}/../assets/fonts/study_hei12.c"
    "${CMAKE_CURRENT_LIST_DIR}/../assets/images/badge_emblem.c"
    "${CMAKE_CURRENT_LIST_DIR}/../assets/images/badge_star.c"
)
target_include_directories(${COMPONENT_LIB} PRIVATE
    "${CMAKE_CURRENT_LIST_DIR}/../assets/images"
)

# 启动循环保护自测开关(默认关闭)。打开后 app_main 末尾会主动 panic,
# 用于验证 boot_guard 能否在连续异常重启后进入安全模式。仅用于设备验证,
# 不要出现在交付固件里:
#   idf.py -B build_selftest -DBADGE_BOOTFAIL_SELFTEST=ON build
option(BADGE_BOOTFAIL_SELFTEST "Panic at the end of app_main to exercise boot_guard" OFF)
if(BADGE_BOOTFAIL_SELFTEST)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE BADGE_BOOTFAIL_SELFTEST=1)
    message(STATUS "BADGE_BOOTFAIL_SELFTEST=ON —— 自测固件会在启动完成后主动 panic")
endif()
