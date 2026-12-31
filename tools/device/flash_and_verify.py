"""Flash the fixed firmware and immediately verify the boot.

Robust against the pre-fix boot loop: the old firmware crashes ~1.8 s after
boot and reboots with zero delay, so esptool's sync can be flaky. Each flash
attempt is therefore retried, and a verify pass runs afterwards.

Usage:
    python _flash_and_verify.py [PORT] [--no-flash]

With no PORT, the first COM port that disappears/reappears is auto-detected.
"""

import re
import subprocess
import sys
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parent
FULL_BIN = ROOT / "firmware/ai-passport/build/FoloToy-AI-Passport-full.bin"
ESPTOOL = Path.home() / ".espressif/python_env/idf5.5_py3.12_env/Scripts/esptool.exe"
PY = Path.home() / ".espressif/python_env/idf5.5_py3.12_env/Scripts/python.exe"

BAUD = "460800"


def find_port() -> str | None:
    try:
        import serial.tools.list_ports as lp
    except ImportError:
        return None
    ports = [p.device for p in lp.comports()]
    return ports[0] if ports else None


def flash(port: str) -> bool:
    cmd = [
        str(ESPTOOL), "--chip", "esp32c3", "--port", port, "--baud", BAUD,
        "--before", "default_reset", "--after", "hard_reset",
        "write_flash", "--flash_mode", "dio", "--flash_freq", "80m",
        "--flash_size", "8MB", "0x0", str(FULL_BIN),
    ]
    print("$", " ".join(cmd), flush=True)
    for attempt in range(1, 4):
        try:
            rc = subprocess.run(cmd, cwd=str(ROOT), timeout=600).returncode
        except subprocess.TimeoutExpired:
            rc = -1
        if rc == 0:
            print(f"烧录成功(第 {attempt} 次尝试)", flush=True)
            return True
        print(f"第 {attempt} 次烧录失败(rc={rc}),2s 后重试…", flush=True)
        time.sleep(2)
    return False


def verify(port: str) -> int:
    rc = subprocess.run(
        [str(PY), str(ROOT / "_verify_boot.py"), port, "30"], cwd=str(ROOT)
    ).returncode
    return rc


def main() -> int:
    args = [a for a in sys.argv[1:] if not a.startswith("--")]
    do_flash = "--no-flash" not in sys.argv
    port = args[0] if args else find_port()

    if not port:
        print("找不到可用串口。请重新插拔 USB-C 线(需支持数据传输)后重试。")
        return 2
    print(f"串口: {port}")

    if not FULL_BIN.exists():
        print(f"缺少合并镜像: {FULL_BIN}")
        return 2
    print(f"镜像: {FULL_BIN.name} ({FULL_BIN.stat().st_size} bytes)")

    if do_flash and not flash(port):
        print("烧录失败。可尝试:按住设备按键再上电使其停在 ROM 下载模式后重试。")
        return 1
    if do_flash:
        print("等待设备重启…", flush=True)
        time.sleep(3)

    rc = verify(port)
    print("\n运行期验证:", "PASS" if rc == 0 else "FAIL")
    return rc


sys.exit(main())
