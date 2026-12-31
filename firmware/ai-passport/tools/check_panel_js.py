#!/usr/bin/env python3
"""页面内嵌 JS 的语法门禁 —— 防止「C 字符串拼接把 JS 注释吃掉」这类事故复发。

背景（真实事故）:
    badge_web.c 里的配置面板页面，其 <script> 内容是**由多个 C 字符串字面量拼接**而成。
    C 在拼接字面量时**不会插入换行**，所以服务给浏览器的 JS 实际上是**一整行**。
    此时 JS 里若出现 `//` 行注释，它会把**后面整段脚本**都注释掉 ——
    结果是浏览器解析 <script> 时报语法错误并整体丢弃：HTML 照常渲染，
    但一个 /api 请求都不会发出，表现为「面板能打开、却永远显示连接中…、字段全空」。
    这个现象极易被误判为设备或网络故障（实际排查花了很多轮）。

本脚本做两件事:
    1. 断言页面 JS 中不出现 `//`（行注释在单行 JS 里是致命的）
    2. 用 node --check 对拼接后的 JS 做真实语法校验

用法:
    python tools/check_panel_js.py            # 检查
    python tools/check_panel_js.py --dump out.js   # 同时导出拼接结果便于人工比对
"""

import argparse
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

MAIN = Path(__file__).resolve().parent.parent / "main"
TARGET = MAIN / "badge_web.c"


def extract_js(src: str) -> str | None:
    """取出 PAGE_HTML 中 <script> … </script> 之间的 C 字符串字面量并拼接。"""
    m = re.search(r'"<script>"(.*?)"</script></body>', src, re.S)
    if not m:
        return None
    parts = re.findall(r'"((?:[^"\\]|\\.)*)"', m.group(1))
    return "".join(p.replace('\\"', '"') for p in parts)


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--dump", metavar="PATH", help="把拼接后的 JS 写到该路径")
    args = ap.parse_args()

    if not TARGET.exists():
        print(f"✗ 找不到 {TARGET}")
        return 2
    src = TARGET.read_text(encoding="utf-8", errors="replace")
    js = extract_js(src)
    if js is None:
        print("✗ 未能在 badge_web.c 中定位 <script> 块(页面结构变了?)")
        return 2
    if args.dump:
        Path(args.dump).write_text(js, encoding="utf-8")
        print(f"已导出拼接后的 JS -> {args.dump}")

    failed = 0

    # 1) 禁止 // 行注释
    n_comment = js.count("//")
    if n_comment:
        print(f"✗ 页面 JS 中出现 {n_comment} 处 `//` —— 在拼接成单行的 JS 里会注释掉后文,必须移除")
        for seg in js.split("//")[1:]:
            print(f"    → {seg[:70]}")
        failed += 1
    else:
        print("✓ 未出现 `//` 行注释")

    # 2) node 语法校验
    node = shutil.which("node") or shutil.which("node.exe")
    if not node:
        print("⚠ 未找到 node,跳过语法校验(仅完成了 // 检查)")
    else:
        with tempfile.NamedTemporaryFile("w", suffix=".js", delete=False,
                                         encoding="utf-8") as f:
            f.write(js)
            tmp = f.name
        r = subprocess.run([node, "--check", tmp], capture_output=True, text=True)
        Path(tmp).unlink(missing_ok=True)
        if r.returncode == 0:
            print("✓ node --check 通过")
        else:
            print("✗ node --check 失败:")
            for line in (r.stderr or "").strip().splitlines()[:8]:
                print("    " + line)
            failed += 1

    print()
    print("结果:", "PASS" if failed == 0 else "FAIL")
    return 0 if failed == 0 else 1


sys.exit(main())
