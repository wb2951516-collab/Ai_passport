# 素材管线（tools/assets）

把项目根目录的原始素材转换成固件可编译的 LVGL 资产（RGB565 C 数组 + 字体子集），
输出到 `firmware/ai-passport/assets/`。

## 依赖

- Python 3.10+，`pip install Pillow`（国内可用 `-i https://mirrors.aliyun.com/pypi/simple/`）
- Node.js ≥ 18（lv_font_conv 经 npx 按需安装，走 npmmirror 源）
- ffmpeg：已内置静态二进制 `_bin/ffmpeg.exe`（gyan.dev B6.0 essentials 构建，
  经 npmmirror 二进制镜像下载；来源与许可见同目录 LICENSE 指引）

## 输入（项目根目录）

| 文件 | 内容 |
|---|---|
| `微信图片_20260920233810_294_393.png` | 狗狗 3×3 九宫格表情拼图 |
| `0e7ea61251fed86ee58c44aaedb44dcf.jpg` | 卡通微信头像（静态） |
| `331102a23c9e16391b7ddd24f3caf09c.mp4` | 卡通动态头像视频 |

## 生成

```bash
bash generate_all.sh
```

| 步骤 | 脚本 | 产物（firmware/ai-passport/assets/…） |
|---|---|---|
| 1 | `split_grid.py` | `images/badge_dogs.c` — 9 张 110×110 圆形表情 |
| 2 | `make_assets.py` | `images/badge_statics.c` — 卡通头像 + 8 枚天气线描图标 |
| 3 | `generate_all.sh`（ffmpeg 抽帧）+ `video_frames.py` | `images/badge_anim.c/.h` — 48 帧 96×96 动画 |
| 4 | `make_fonts.py` | `fonts/app_font_16/22/num_28.c` — 思源黑体子集 |

## 约定

- 像素格式统一 **小端 RGB565**（BSP 显示层 `swap_bytes=true` 负责转大端给 ST7789）。
- 圆形形象统一压平到纸白底 `#FAF7F0`，不需要 alpha 平面。
- 狗狗表情顺序由拼图行主序决定（0=吐舌笑 … 5=微笑/空闲 … 6=兴奋/秒记 … 7=哈欠/低电）。
- 字体覆盖 = ASCII + `chars_common.txt`（常用汉字 + UI 文案 + 航司/城市词汇）。
  用户姓名中超出覆盖集的字符会显示为占位框；往 `chars_common.txt` 追加字符后重新生成即可。
- 动画参数：96×96、8fps、最多 48 帧（改 `generate_all.sh` 中 ffmpeg 参数与
  `video_frames.py` 常量，两处需同步）。
- 所有脚本幂等：同输入 → 同输出。原始素材不进固件仓库。
