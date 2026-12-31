#!/usr/bin/env bash
# Regenerate every badge asset into firmware/ai-passport/assets/.
# Requirements: Python 3.12 + Pillow (split/make_assets),
# Node.js >= 18 for lv_font_conv (installed on demand via npmmirror).
#
# 卡通动画帧管线(video_frames.py + ffmpeg 抽帧)已移除:动画资产共 3.5MB,
# 2026-10 泛化迭代中砍掉,flash 换给自定义头像上传 storage 分区。
set -euo pipefail

cd "$(dirname "$0")"

echo "== 1/3 split 3x3 dog grid =="
python split_grid.py

echo "== 2/3 static assets (cartoon avatar + weather icons + tomato) =="
python make_assets.py
python make_tomato.py
python make_tables.py

echo "== 3/3 font subsets =="
python make_fonts.py

echo "all assets generated."
