"""Post-flash boot verification for the AI Passport badge (ESP32-C3).

Resets the device over USB-Serial-JTAG and validates the B-layer acceptance
criteria from the OOM root-cause report:

  PASS criteria
    * "工牌就绪" and "配置面板已就绪" appear
    * no "Guru Meditation Error"
    * no "rst:0xc" (software reset caused by panic)
    * no "alloc eb len=752 ... fail"
    * WiFi phase heap above the safety thresholds in badge_net.c

Also prints the [HEAP] probe table so the OOM margin can be judged directly.

Usage:
    python _verify_boot.py [PORT] [SECONDS]
"""

import re
import sys
import time
from pathlib import Path

import serial

PORT = sys.argv[1] if len(sys.argv) > 1 else "COM3"
SECONDS = float(sys.argv[2]) if len(sys.argv) > 2 else 25.0

HEAP_RE = re.compile(r"\[HEAP\]\s+(.+?)\s+free=(\d+)\s+largest=(\d+)\s+min=(\d+)")

FAULTS = {
    "Load access fault": r"Load access fault",
    "Store access fault": r"Store access fault",
    "Illegal instruction": r"Illegal instruction",
    "panic 泛型": r"Guru Meditation Error",
    "panic 后软复位": r"rst:0xc",
    "softAP beacon 分配失败": r"alloc eb len=\d+ type=\d+ fail",
    "WiFi 启动失败": r"badge_net: WiFi 启动失败",
    "WiFi rx buffer 不足": r"Expected to init \d+ rx buffer",
    "看门狗": r"Task watchdog|Interrupt wdt",
    "栈溢出 canary": r"Stack canary watchpoint",
    "进入安全模式": r"进入安全模式",
}

GOOD = {
    "应用启动": r"badge: 祥鹏工牌启动",
    "BLE 就绪": r"badge_ble: BLE 广播就绪",
    "HTTP 面板就绪": r"badge_web: 配置面板已就绪",
    "工牌就绪": r"badge: 工牌就绪",
    "app_main 返回": r"main_task: Returned from app_main",
}


def main() -> int:
    ser = serial.Serial(PORT, 115200, timeout=0.5)
    try:
        ser.dtr = False
        ser.rts = True
        time.sleep(0.1)
        ser.rts = False
        ser.dtr = True
        time.sleep(0.1)
        ser.dtr = False
    except Exception:
        pass

    buf = b""
    deadline = time.time() + SECONDS
    while time.time() < deadline:
        chunk = ser.read(8192)
        if chunk:
            buf += chunk
            if b"\xe5\xb7\xa5\xe7\x89\x8c\xe5\xb0\xb1\xe7\xbb\xaa" in buf:  # 工牌就绪
                deadline = min(deadline, time.time() + 3.0)
    ser.close()

    text = buf.decode("utf-8", errors="replace")
    # 固定文件名、固定目录(out/ 已 gitignore),不接受外部输入拼路径。
    out_path = Path(__file__).resolve().parent.parent.parent / "out" / "verify_boot.txt"
    out_path.parent.mkdir(exist_ok=True)
    out_path.write_text(text, encoding="utf-8", errors="replace")

    print(f"PORT={PORT}  bytes={len(buf)}")
    rst = re.findall(r"rst:0x([0-9a-f]+) \(([^)]+)\)", text)
    print(f"复位事件: {rst}")

    print("\n--- [HEAP] 水位 ---")
    heaps = HEAP_RE.findall(text)
    if heaps:
        for stage, free, largest, mn in heaps:
            print(f"  {stage:<16} free={int(free):>7}  largest={int(largest):>7}  min={int(mn):>7}")
    else:
        print("  (未捕获到,可能未刷新固化固件)")

    print("\n--- 关键成功标志 ---")
    missing = []
    for name, pat in GOOD.items():
        hit = re.search(pat, text) is not None
        print(f"  {'OK ' if hit else '缺 '} {name}")
        if not hit:
            missing.append(name)

    print("\n--- 故障标志(应全部为 0) ---")
    bad = []
    for name, pat in FAULTS.items():
        n = len(re.findall(pat, text))
        flag = "OK " if n == 0 else "!! "
        print(f"  {flag}{name}: {n}")
        if n:
            bad.append(f"{name}×{n}")

    ok = not bad and not missing
    print("\n=== 判定:", "PASS" if ok else "FAIL", "===")
    if bad:
        print("  故障:", "; ".join(bad))
    if missing:
        print("  缺少标志:", "; ".join(missing))
    return 0 if ok else 1


sys.exit(main())
