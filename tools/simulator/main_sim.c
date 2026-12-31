// tools/simulator/main_sim.c —— 工牌 UI 模拟器:SDL 窗口复现固件主页面。
//
// 运行(WSL,WSLg 窗口显示在 Windows 桌面):
//   cd tools/simulator && cmake -B build && cmake --build build && ./build/badge_sim
//
// 键盘模拟三键与状态:
//   ↑ / ↓            形象切换(等同工牌 UP/DOWN)
//   Shift+↑          切换主题(等同工牌 UP 双击)
//   b                电量演示循环 78% → 15%(变红+哈欠) → 8%(严重低电) → 100%(充电)
//   i                重放「已连接 IP」提示条
//   Esc / q          退出
//
// 截图模式(渲染若干帧后保存 BMP 退出,便于自动检查):
//   ./build/badge_sim --shot shot.bmp [--frames 60] [--down N] [--lowbat]
#include "badge_config.h"
#include "badge_config.h"
#include "badge_net.h"
#include "badge_theme.h"
#include "sim_shim.h"

#include "lvgl.h"
#include "drivers/sdl/lv_sdl_window.h"

#include "SDL.h"
#include <ctype.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// badge_ui 的公开接口(固件 main/badge_ui.h,经 -I main 引入)
void badge_ui_start(void);
void badge_ui_avatar_step(int dir);
void badge_ui_notify_config_changed(void);
void badge_ui_show_ip(const char *ip);

// badge_avatar 的公开接口(BADGE_SIM 桩:SIM_AVATAR_CUSTOM=1 时头像位有效)
void badge_avatar_init(void);

// 功能页调度器(badge_pages.h)
void badge_pages_init(void);
void badge_pages_cycle(void);

badge_net_state_t g_badge_net;

static void fill_default_config(void)
{
    memset(&g_badge_cfg, 0, sizeof(g_badge_cfg));
    snprintf(g_badge_cfg.name, sizeof(g_badge_cfg.name), "王小明");
    snprintf(g_badge_cfg.dept, sizeof(g_badge_cfg.dept), "地服部");
    snprintf(g_badge_cfg.center, sizeof(g_badge_cfg.center), "供应商管理中心");
    snprintf(g_badge_cfg.qr, sizeof(g_badge_cfg.qr),
             "MECARD:N:王小明;TEL:;ORG:祥鹏航空;;");
    snprintf(g_badge_cfg.seal_text, sizeof(g_badge_cfg.seal_text), "祥鹏");
    snprintf(g_badge_cfg.org_en, sizeof(g_badge_cfg.org_en), "LuckyAir");
    snprintf(g_badge_cfg.org_cn, sizeof(g_badge_cfg.org_cn), "祥鹏航空");
    snprintf(g_badge_cfg.city, sizeof(g_badge_cfg.city), "昆明");
    g_badge_cfg.lat = 25.0389;
    g_badge_cfg.lon = 102.7183;
    g_badge_cfg.avatar_mode = 2;   // 狗狗表情
    g_badge_cfg.dog_expr = 5;      // 微笑(空闲)
    g_badge_cfg.theme = 0;         // 纸白祥鹏
    if (getenv("SIM_THEME")) {
        g_badge_cfg.theme = (uint8_t)atoi(getenv("SIM_THEME"));
    }
}

static void fill_default_net(void)
{
    memset(&g_badge_net, 0, sizeof(g_badge_net));
    g_badge_net.sta_connected = true;
    g_badge_net.sta_has_ip = true;
    g_badge_net.time_synced = true;
    snprintf(g_badge_net.ip_str, sizeof(g_badge_net.ip_str), "192.168.1.66");
    snprintf(g_badge_net.ap_ssid, sizeof(g_badge_net.ap_ssid), "LuckyBadge-A1B2");
    g_badge_net.weather_valid = true;
    g_badge_net.temperature = 22.0f;
    g_badge_net.weather_code = 2;  // 多云(带图标)
}

static void cycle_battery(void)
{
    static int step;
    static const int socs[] = { 15, 8, 100, 78 };
    g_sim_power.soc = socs[step % 4];
    g_sim_power.low = g_sim_power.soc <= 20;
    g_sim_power.critical = g_sim_power.soc <= 10;
    g_sim_power.charging = g_sim_power.soc >= 100;
    step++;
    printf("[sim] battery -> %d%%\n", g_sim_power.soc);
}

static void simulate_ip_toast(void)
{
    badge_ui_show_ip("192.168.1.66");
}

static int save_screenshot(lv_display_t *disp, const char *path)
{
    SDL_Renderer *renderer = lv_sdl_window_get_renderer(disp);
    if (!renderer) {
        fprintf(stderr, "无 SDL renderer\n");
        return 1;
    }
    SDL_Surface *shot = SDL_CreateRGBSurfaceWithFormat(0, 240, 320, 24,
                                                       SDL_PIXELFORMAT_RGB24);
    if (!shot) return 1;
    if (SDL_RenderReadPixels(renderer, NULL, SDL_PIXELFORMAT_RGB24,
                             shot->pixels, shot->pitch) != 0) {
        fprintf(stderr, "读取像素失败: %s\n", SDL_GetError());
        SDL_FreeSurface(shot);
        return 1;
    }
    int rc = SDL_SaveBMP(shot, path);
    SDL_FreeSurface(shot);
    if (rc == 0) printf("[sim] 截图已保存: %s\n", path);
    return rc;
}

int main(int argc, char **argv)
{
    const char *shot_path = NULL;
    const char *ctl_dir = "/tmp/badge_ctl";  // WSL 原生 FS:避免 drvfs 跨盘 I/O 卡顿
    int frames = 60;
    int downs = 0;
    bool lowbat = false;
    const char *rename_arg = NULL;
    int pages = 0;   // --page N:进入功能页(1=勿扰屏 2=番茄钟 3=倒数日)
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--shot") && i + 1 < argc) shot_path = argv[++i];
        else if (!strcmp(argv[i], "--frames") && i + 1 < argc) frames = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--down") && i + 1 < argc) downs = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--page") && i + 1 < argc) pages = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--lowbat")) lowbat = true;
        else if (!strcmp(argv[i], "--rename") && i + 1 < argc) rename_arg = argv[++i];
        else if (!strcmp(argv[i], "--ctl") && i + 1 < argc) ctl_dir = argv[++i];
    }

    fill_default_config();
    if (getenv("SIM_AVATAR")) {
        g_badge_cfg.avatar_mode = (uint8_t)atoi(getenv("SIM_AVATAR"));
    }
    fill_default_net();
    badge_avatar_init();   // SIM_AVATAR_CUSTOM=1 时提供测试图案(验证 RGB565A8 渲染)
    if (lowbat) {
        g_sim_power.soc = 8;
        g_sim_power.low = true;
        g_sim_power.critical = true;
    }

    if (SDL_Init(SDL_INIT_VIDEO) != 0) {
        fprintf(stderr, "SDL init 失败: %s\n", SDL_GetError());
        return 1;
    }

    lv_init();
    // SDL 窗口即 240x320 屏幕(ST7789 的替身),渲染代码与固件完全相同。
    lv_display_t *disp = lv_sdl_window_create(240, 320);
    if (!disp) {
        fprintf(stderr, "SDL 窗口创建失败\n");
        return 1;
    }
    lv_sdl_window_set_title(disp, "祥鹏工牌 · UI 模拟器");
    lv_sdl_mouse_create();

    badge_theme_init(g_badge_cfg.theme);  // 主题先于 UI 构建(调色板/图片按主题取)
    badge_ui_start();
    badge_pages_init();

    // 功能页截图入口:进入指定页(UP 长按的等价路径,页内保持常亮)。
    for (int i = 0; i < pages; i++) badge_pages_cycle();

    // ctl(网页预览)模式:窗口最小化到任务栏(隐藏会被 SDL 关闭事件/渲染路径踩崩)。
    // 想完全无窗口可改用 Xvfb 等虚拟显示方案。
    if (ctl_dir) {
        SDL_Window *win = lv_sdl_window_get_window(disp);
        if (win) SDL_MinimizeWindow(win);
    }

    // 模拟 /api/config POST 的等价路径:改 g_badge_cfg → notify → 1s 内屏幕刷新
    if (rename_arg) {
        char buf[128];
        snprintf(buf, sizeof(buf), "%s", rename_arg);
        char *c1 = strchr(buf, ',');
        char *c2 = c1 ? strchr(c1 + 1, ',') : NULL;
        if (c1) *c1 = '\0';
        if (c2) *c2 = '\0';
        snprintf(g_badge_cfg.name, sizeof(g_badge_cfg.name), "%s", buf);
        if (c1) snprintf(g_badge_cfg.dept, sizeof(g_badge_cfg.dept), "%s", c1 + 1);
        if (c2) snprintf(g_badge_cfg.center, sizeof(g_badge_cfg.center), "%s", c2 + 1);
        badge_config_save();
        badge_ui_notify_config_changed();
    }

    for (int i = 0; i < downs; i++) badge_ui_avatar_step(-1);
    SDL_Renderer *renderer = lv_sdl_window_get_renderer(disp);
    int ctl_frame_slot = 0;
    Uint32 last_publish = 0;

    int rendered = 0;
    bool quit = false;
    while (!quit) {
        SDL_Event event;
        while (SDL_PollEvent(&event)) {
            // ctl 模式忽略窗口关闭事件:预览生命周期由进程管理,防止误关断流。
            if (event.type == SDL_QUIT && !ctl_dir) quit = true;
            else if (event.type == SDL_KEYDOWN && !shot_path) {
                switch (event.key.keysym.sym) {
                case SDLK_UP:
                    if (event.key.keysym.mod & KMOD_LSHIFT) badge_theme_next();
                    else badge_ui_avatar_step(+1);
                    break;
                case SDLK_DOWN:  badge_ui_avatar_step(-1); break;
                case SDLK_b: cycle_battery(); break;
                case SDLK_i: simulate_ip_toast(); break;
                case SDLK_ESCAPE:
                case SDLK_q: quit = true; break;
                default: break;
                }
            }
        }

        // 网页端虚拟按键:消费 ctl 目录下 press_<计数> 文件,内容为键号(0..5)。
        // 消费后删除;若删除失败(drvfs 文件锁)则记入跳过表,同一文件不会二次触发。
        if (ctl_dir) {
            static int pending[6];
            DIR *dir = opendir(ctl_dir);
            if (dir) {
                struct dirent *entry;
                while ((entry = readdir(dir)) != NULL) {
                    if (strncmp(entry->d_name, "press_", 6) != 0) continue;
                    char path[512];
                    snprintf(path, sizeof(path), "%s/%s", ctl_dir, entry->d_name);
                    FILE *f = fopen(path, "rb");
                    if (!f) continue;
                    int key = -1;
                    if (fscanf(f, "%d", &key) != 1) key = -1;
                    fclose(f);
                    remove(path);
                    if (key >= 0 && key < 6) pending[key] = 1;
                }
                closedir(dir);
            }
            for (int k = 0; k < 6; k++) {
                if (!pending[k]) continue;
                pending[k] = 0;
                switch (k) {
                case 0: badge_ui_avatar_step(+1); break;
                case 1: badge_ui_avatar_step(-1); break;
                case 2: break;   // 预留(原录音触发已随妙记移除)
                case 3: cycle_battery(); break;
                case 4: simulate_ip_toast(); break;
                case 5: badge_theme_next(); break;
                default: break;
                }
            }
        }

        lv_tick_inc(5);
        lv_timer_handler();
        SDL_Delay(5);

        // 网页端帧发布:约 3fps,双缓冲写 frame_a/b.bmp,最后更新 frame.txt。
        if (ctl_dir && SDL_GetTicks() - last_publish > 300) {
            last_publish = SDL_GetTicks();
            char path[512], txt[512];
            snprintf(path, sizeof(path), "%s/frame_%c.bmp", ctl_dir, ctl_frame_slot ? 'b' : 'a');
            SDL_Surface *shot = SDL_CreateRGBSurfaceWithFormat(0, 240, 320, 24,
                                                               SDL_PIXELFORMAT_RGB24);
            if (shot) {
                if (SDL_RenderReadPixels(renderer, NULL, SDL_PIXELFORMAT_RGB24,
                                         shot->pixels, shot->pitch) == 0) {
                    SDL_SaveBMP(shot, path);
                    snprintf(txt, sizeof(txt), "%s/frame.txt", ctl_dir);
                    FILE *f = fopen(txt, "w");
                    if (f) {
                        fputc(ctl_frame_slot ? 'b' : 'a', f);
                        fclose(f);
                    }
                    ctl_frame_slot = !ctl_frame_slot;
                }
                SDL_FreeSurface(shot);
            }
        }

        if (shot_path && ++rendered >= frames) {
            save_screenshot(disp, shot_path);
            quit = true;
        }
    }
    lv_sdl_quit();
    SDL_Quit();
    return 0;
}
