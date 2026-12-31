# 刷机指引

固件交付物：`firmware/ai-passport/build/FoloToy-AI-Passport-full.bin`（0x0 起刷的合并镜像，含引导、分区表、应用与全部资源；泛化版约 4.5MB，比旧版小）。

> 刷机会覆盖设备上的原有固件与设置。想再玩小智语音对话时，用同样的方法刷回官方固件即可，两种固件随时互切。

> ⚠ **2026-10 泛化版分区表已变**（factory 缩到 5MB、新增 3MB storage 自定义上传分区）。
> 从旧版工牌固件升级**必须整包重刷 full.bin**（分区表 + 应用一起换，网页刷机器从 0x0 写入即是）。
> ⚠ **整包刷机会清空全部配置**（姓名/WiFi/主题等 NVS 会被镜像填充区覆盖）：
> 刷完首次开机会回到「未配网」状态，需连热点 `LuckyBadge-XXXX`（密码 12345678）重新配网、
> 重新填写个人信息，并重新上传自定义头像/LOGO（上传图存在 storage 分区，随刷机一并清空）。
>
> 💡 **只想更新固件、保留配置**：分区表+app 分开刷（NVS 在 0x9000，不受影响）——
> ```bash
> python -m esptool --chip esp32c3 --port COM口 --baud 460800 write_flash \
>     0x8000 firmware/ai-passport/build/partition_table/partition-table.bin \
>     0x10000 firmware/ai-passport/build/FoloToy-AI-Passport.bin
> ```
> ⚠ 前提是两次刷机之间**分区表未变**（factory 仍从 0x10000 起）；分区表变过就必须整包重刷。
> 固件内上传的头像/LOGO 存 storage 分区，只有分区表把 storage 挪位置才会丢。

## 方式一：官方网页刷机器（推荐，无需安装任何工具）

1. 用支持数据传输的 USB-C 线连接工牌与电脑（不能是纯充电线）
2. 打开官方刷机页：<https://ai-passport.folotoy.cn/tools/web-flasher/>
3. 选择 AI Passport 设备，加载本地 `FoloToy-AI-Passport-full.bin`，从地址 `0x0` 写入
4. 等待校验完成后拔插 USB，设备自动开机进入工牌页面

## 方式二：esptool 命令行

```bash
pip install esptool
python -m esptool --chip esp32c3 --port COM口 --baud 460800 \
    write_flash --flash_mode dio --flash_freq 80m --flash_size 8MB \
    0x0 firmware/ai-passport/build/FoloToy-AI-Passport-full.bin
```

Windows 下 COM 口在「设备管理器 → 端口」中查看（设备插入后出现 USB 串行设备）。

## 首次开机

1. 屏幕进入「登机牌」主页面，天气区域显示「未配网」
2. 手机连接热点 `LuckyBadge-XXXX`（密码 `12345678`）
3. 浏览器打开 `http://192.168.4.1` → 选择 WiFi → 输入密码 → 连接
4. 屏幕显示设备 IP 后，同一 WiFi 下任意设备浏览器访问该 IP 即可打开配置面板

## 自己编译（可选）

需要 Docker（推荐）或本机 ESP-IDF 5.5.3：

```bash
cd firmware/ai-passport
docker run --rm -v "${PWD}:/project" -w /project -e IDF_GIT_SAFE_DIR=/project \
    espressif/idf:v5.5.3 ./tools/validate.sh --firmware
# 产物: build/FoloToy-AI-Passport-full.bin
```

完整门禁（含静态检查与 host 测试）：`./tools/validate.sh`。
