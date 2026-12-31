# Lucky Badge · 电子工牌固件

<p align="center">
  <img src="https://img.shields.io/badge/version-v2.0.0-blue?style=flat-square" alt="v2.0.0">
  <a href="/LICENSE"><img src="https://img.shields.io/badge/license-MIT-green?style=flat-square" alt="MIT"></a>
  <img src="https://img.shields.io/badge/chip-ESP32--C3-red?style=flat-square" alt="ESP32-C3">
  <img src="https://img.shields.io/badge/UI-LVGL%209-purple?style=flat-square" alt="LVGL 9">
</p>

把 **FoloToy AI Passport**（ESP32-C3 可穿戴开发板，240×320 彩屏 + 三按键 + 520mAh 电池）变成一块**可定制的电子工牌**：
登机牌 × 印章风格的界面、四套配色主题、手机面板自助换头像/公司 LOGO、二维码名片、天气时钟、
会议勿扰屏、番茄钟、倒数日——熄屏一分钟后进入 doze 深度省电，一块电池撑过整个工作日。

[English](#english) · **简体中文**

---

## 功能一览

| 模块 | 说明 |
|---|---|
| **工牌主页** | 头像 · 姓名/部门/中心 · 二维码名片 · 时间 · 天气 · 电量，「撕票虚线」登机牌版式 |
| **全屏自助定制** | 手机浏览器打开设备面板：姓名/部门、**印章字**、**公司中英文名**、**上传自定义头像（自动裁圆）**、**上传公司 LOGO**、二维码内容、天气城市——全部即改即生效、断电保存 |
| **四套主题** | 纸白祥鹏 / 青瓷雾蓝 / 燕麦赭石 / 墨玉玄夜，UP 双击实时切换 |
| **形象系统** | 卡通 → 自定义上传 → 狗狗 9 表情（低电量自动打哈欠） |
| **会议勿扰屏** | 全屏 64px 大字「会议中 / 专注中 / 暂离」+ 时钟，放工位上就是实体状态牌 |
| **番茄钟** | 25/5 循环，UP/DOWN 调时长，当日完成数持久化，招牌番茄随状态变化 |
| **倒数日** | 面板配置最多 5 条，设备显示「还有 N 天」 |
| **学习卡片** | 长按 OK 进入，翻卡阅读（内容可替换，见 `tools/assets/make_study_cards.py`） |
| **省电** | 熄屏 1 分钟 → WiFi/BLE/面板全停 + CPU 40MHz，任意键秒醒并自动重连同步 |
| **配网** | BLE 配网 + 热点 `LuckyBadge-XXXX` 网页配网双通道 |

## 按键

| 操作 | 效果 |
|---|---|
| UP / DOWN 短按 | 切换形象 |
| UP 双击 | 切换主题 |
| DOWN 双击 | 重开配网热点 |
| OK 短按 / 长按 | 唤醒屏幕 / 进入学习卡片 |
| **UP 长按** | **循环功能页：勿扰屏 → 番茄钟 → 倒数日 → 主页** |
| UP+DOWN 长按 | 清除 WiFi 配置重新配网 |

## 快速开始

1. **刷机**：下载 [Releases](../../releases) 中的 `FoloToy-AI-Passport-full.bin`，用[官方网页刷机器](https://ai-passport.folotoy.cn/tools/web-flasher/) 从地址 `0x0` 写入（数据线须支持传输）
2. **配网**：手机连热点 `LuckyBadge-XXXX`（密码 `12345678`）→ 浏览器打开 `http://192.168.4.1` → 选 WiFi → 连接
3. **定制**：同一局域网浏览器访问屏幕显示的设备 IP → 填信息、传头像/LOGO、配倒数日 → 保存

> ⚠ 从旧版工牌固件升级请**整包重刷**（分区表有变，整包刷会清空配置，需重新配网）。

## 自己编译

需要 **ESP-IDF v5.5.3** + Python 3（Pillow）+ Node.js（字体生成用 `lv_font_conv`）：

```bash
cd firmware/ai-passport
idf.py set-target esp32c3
idf.py build
idf.py merge-bin -o build/FoloToy-AI-Passport-full.bin   # 产出整包镜像
```

重新生成内置资产（头像/图标/字体子集）：

```bash
cd tools/assets && bash generate_all.sh
```

UI 模拟器（WSL/Linux + SDL2，复用固件同一份 UI 代码，不出真机也能调界面）：

```bash
cd tools/simulator && cmake -B build && cmake --build build && ./build/badge_sim
```

## 仓库结构

```
firmware/ai-passport/   固件工程（ESP-IDF；基于 FoloToy 开源基线，含 BSP/测试/CI）
  main/badge_*.c          工牌应用：UI / 主题 / 配置 / 网络 / 电源 / 上传 / 功能页
  components/bsp/         板级支持（ST7789 屏、CW2017 电量计、ADC 按键梯、ES8311 音频）
  assets/                 生成物：4 主题图片、GB2312 全集字库子集（勿手改）
  partitions.csv          nvs / phy / factory 6.5MB / storage 1.44MB（上传图位槽）
tools/assets/            资产管线：拆九宫格、画番茄、字体子集、查找表
tools/simulator/         LVGL SDL 模拟器 + 网页预览
tools/device/            刷机 / 启动验证 / 串口抓取脚本
docs/                    使用说明：README、刷机指引、NFC 名片
```

## 技术要点（给想改的人）

- **分区**：`factory 6.5MB` 装 app + 字库；`storage 1.44MB`（`data,0x40`）是裸分区，头像/LOGO 以 **RGB565+A8 双平面** 存两个位槽，8 字节头最后写入作为提交标记——上传中途断电不会留下半截图
- **上传链路**：浏览器 `canvas` 完成裁圆/缩放/RGB565 转换 → `POST /api/avatar` `/api/logo` 原始字节流式写分区 → `esp_partition_mmap` 零拷贝渲染。设备端零解码负担
- **字库**：GB2312 全集 6763 字（含人名地名二级字），`lv_font_conv` 压缩 + `LV_FONT_FMT_TXT_LARGE`；勿扰屏另有仅含 7 字的 64px 大字字体
- **doze 省电**：熄屏 60s 后停 WiFi / 停 BLE 广播 / LCD Sleep In / 暂停 UI 定时器 / DFS 降到 40MHz；充电中、热点开着、勿扰屏/番茄钟页内不进入
- **HTTP 面板**：单文件内嵌 HTML/JS（C 字符串），10 条路由，`tools/check_panel_js.py` 做语法门禁（防 C 拼接吃掉 JS 注释）

## 许可证

[MIT](LICENSE)。固件基线来自 [FoloToy AI Passport](https://github.com/FoloToy/ai-passport)（MIT）。
内置的示例头像图片为项目维护者个人素材，仅供演示——**fork 后请替换为你自己的**。

---

## English

Turn the **FoloToy AI Passport** (ESP32-C3 wearable, 240×320 color display, 3 buttons, 520mAh battery) into a **fully customizable electronic badge**: boarding-pass × seal UI, four color themes, self-service avatar / company-LOGO upload from the phone browser, QR business card, weather + clock, a do-not-disturb status screen, a pomodoro timer and countdown-days — with a doze power mode that gets you through a full workday on one charge.

| | |
|---|---|
| **Customize everything from your phone** | Name, seal text, company name, **avatar** (auto-cropped circle), **company LOGO**, QR payload, weather city — all from the device's web panel at its IP |
| **Buttons** | UP/DOWN: avatar · UP double: theme · **UP long-press: cycle DND → Pomodoro → Countdown** · OK long-press: study cards · UP+DOWN long: reset WiFi |
| **Flash** | Grab `FoloToy-AI-Passport-full.bin` from [Releases](../../releases), write at `0x0` with the [official web flasher](https://ai-passport.folotoy.cn/tools/web-flasher/) |
| **Provision** | Join hotspot `LuckyBadge-XXXX` (pwd `12345678`) → `http://192.168.4.1` → pick your WiFi |
| **Build** | ESP-IDF v5.5.3: `cd firmware/ai-passport && idf.py build && idf.py merge-bin` |
| **Simulator** | `cd tools/simulator && cmake -B build && cmake --build build && ./build/badge_sim` (WSL/Linux + SDL2) |

**Tech notes** — `storage` partition (1.44 MB, raw) holds avatar/LOGO as RGB565+A8 with an 8-byte commit header (power-loss safe); upload is streamed straight to flash and rendered zero-copy via `esp_partition_mmap`. Fonts: full GB2312 (6763 chars, compressed) + a 7-glyph 64px font for the DND screen. Doze: 60s after screen-off → WiFi off, BLE adv off, LCD sleep, UI timers paused, CPU 40MHz; any key wakes and reconnects.

**License** — [MIT](LICENSE). Firmware baseline: [FoloToy AI Passport](https://github.com/FoloToy/ai-passport) (MIT). The bundled sample avatar images are the maintainer's personal material, for demo only — **replace them with your own after forking**.
