# UI 模拟器（烧录前本机预览）

在 PC 上以 SDL 窗口运行固件的**同一份 UI 代码**（`main/badge_ui.c` + 生成的资产），
所见即刷机后屏幕所绘。窗口经 WSLg 显示在 Windows 桌面；也支持**网页预览模式**
（浏览器/侧边栏打开，带虚拟按键，适合一边看一边改）。

## 首次准备（WSL，一次性）

```bash
wsl -d Ubuntu-24.04 -u root
apt-get install -y libsdl2-dev cmake
```

## 编译与运行

```bash
cd /mnt/d/AI-coding/Project_pending_iteration/Ai_passport/tools/simulator
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j

./build/badge_sim                                    # 交互模式:WSLg 窗口 + 键盘
./build/badge_sim --ctl ctl &                        # 后台帧模式(配合网页预览)
python3 serve.py ctl 8321 &                          # 网页预览服务
# 浏览器打开 http://127.0.0.1:8321
```

## 网页预览模式（推荐,可在 ZCode 侧边栏打开）

打开 [http://127.0.0.1:8321](http://127.0.0.1:8321)：
- 页面每 300ms 自动刷新画面（约 3fps）
- 虚拟按键与键盘映射一致：▲▼ 形象 / 长按OK 妙记 / 电量演示 / IP 提示条
- 实现无网络代码：`badge_sim --ctl ctl` 以双缓冲写 `frame_a/b.bmp` 并消费
  `press_*` 按键文件；`serve.py`（仅标准库）负责 HTTP

## 键盘映射（窗口交互模式）

| 按键 | 效果 |
|---|---|
| ↑ / ↓ | 形象切换（等同工牌 UP/DOWN，含狗狗 9 表情） |
| 空格 | 妙记触发/停止（REC 印章闪烁 + 狗狗吐舌） |
| b | 电量演示：78% → 15%（红+哈欠）→ 8% → 100%（充电常亮）→ 循环 |
| i | 重放「已连接 IP」提示条 |
| Esc / q | 退出 |

## 截图模式（无交互，自动退出，便于存档对比）

```bash
./build/badge_sim --shot shots/preview.bmp --frames 400 [--rec] [--lowbat] [--down N]
```

`--frames 400` 约需 2 秒渲染（让 1s 时钟定时器至少跑一轮，时间/天气/电量才会显示）。

## 改了 UI/资产后如何刷新预览

1. 改 `main/badge_ui.c` → `cmake --build build -j` 后重启 `badge_sim`
2. 改素材 → 先在项目根 `tools/assets/` 跑 `bash generate_all.sh`，再重编模拟器与固件

## 模拟器与固件的差异（仅环境，渲染代码零改动）

- 屏幕输出：`lv_sdl_window`（SDL）替代 ST7789 SPI 面板
- 数据：时间用真实系统时间（UTC+8 换算同固件），天气/电量/IP 为内置假数据
- NVS/网络/BLE/按键硬件：以桩替代（`shims/`），配置保存只打印
