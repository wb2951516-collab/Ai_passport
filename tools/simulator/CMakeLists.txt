cmake_minimum_required(VERSION 3.16)
project(badge_sim C)

set(LVGL_DIR ${CMAKE_CURRENT_SOURCE_DIR}/../../firmware/ai-passport/managed_components/lvgl__lvgl)
set(MAIN_DIR ${CMAKE_CURRENT_SOURCE_DIR}/../../firmware/ai-passport/main)

add_executable(badge_sim
    main_sim.c
    sim_shim.c
    ${MAIN_DIR}/badge_theme.c
    ${MAIN_DIR}/badge_ui.c
    ${MAIN_DIR}/badge_avatar.c
    ${MAIN_DIR}/badge_weather_map.c
    ${MAIN_DIR}/badge_dnd.c
    ${MAIN_DIR}/badge_pomo.c
    ${MAIN_DIR}/badge_days.c
    ${MAIN_DIR}/badge_days_math.c
    ${MAIN_DIR}/badge_pages.c
    ${LVGL_DIR}/src/lv_init.c
    ${LVGL_DIR}/src/drivers/sdl/lv_sdl_window.c
    ${LVGL_DIR}/src/drivers/sdl/lv_sdl_mouse.c
    ${LVGL_DIR}/src/drivers/sdl/lv_sdl_keyboard.c
)

# LVGL 其余源码整体纳入(9.x 按目录切分,直接递归收集最省心)。
file(GLOB_RECURSE LVGL_SOURCES
    ${LVGL_DIR}/src/*.c
)
# 防重:上面已单独列出的 SDL/入口文件从 glob 中剔除。
list(REMOVE_ITEM LVGL_SOURCES
    ${LVGL_DIR}/src/lv_init.c
    ${LVGL_DIR}/src/drivers/sdl/lv_sdl_window.c
    ${LVGL_DIR}/src/drivers/sdl/lv_sdl_mouse.c
    ${LVGL_DIR}/src/drivers/sdl/lv_sdl_keyboard.c
)
target_sources(badge_sim PRIVATE ${LVGL_SOURCES})

# 工牌资产:4 主题 dogs/cartoon/表 + 字体子集(与固件同一份)。
target_sources(badge_sim PRIVATE
    ${MAIN_DIR}/../assets/images/badge_dogs_t0.c
    ${MAIN_DIR}/../assets/images/badge_dogs_t1.c
    ${MAIN_DIR}/../assets/images/badge_dogs_t2.c
    ${MAIN_DIR}/../assets/images/badge_dogs_t3.c
    ${MAIN_DIR}/../assets/images/badge_statics_t0.c
    ${MAIN_DIR}/../assets/images/badge_statics_t1.c
    ${MAIN_DIR}/../assets/images/badge_statics_t2.c
    ${MAIN_DIR}/../assets/images/badge_statics_t3.c
    ${MAIN_DIR}/../assets/images/badge_tables.c
    ${MAIN_DIR}/../assets/images/badge_tomato.c
    ${MAIN_DIR}/../assets/fonts/app_font_14.c
    ${MAIN_DIR}/../assets/fonts/app_font_16.c
    ${MAIN_DIR}/../assets/fonts/app_font_22.c
    ${MAIN_DIR}/../assets/fonts/app_font_num_28.c
    ${MAIN_DIR}/../assets/fonts/dnd_font_64.c
)

target_include_directories(badge_sim PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_CURRENT_SOURCE_DIR}/shims
    ${CMAKE_CURRENT_SOURCE_DIR}/../../firmware/ai-passport/components/bsp/include
    ${LVGL_DIR}
    ${LVGL_DIR}/src
    ${MAIN_DIR}
    ${MAIN_DIR}/../assets/images
)

target_compile_definitions(badge_sim PRIVATE
    LV_CONF_INCLUDE_SIMPLE
    LV_USE_SDL=1
    BADGE_SIM=1
)

# 找不到 lv_conf 时回退到 LV_CONF_PATH 显式指定。
target_compile_options(badge_sim PRIVATE -Wall)

find_package(SDL2 REQUIRED)
target_link_libraries(badge_sim PRIVATE SDL2::SDL2 m)
