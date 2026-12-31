"""Validate / drive the badge's BLE provisioning GATT service from the host.

Scans for the device by name prefix, connects, enumerates the NUS service,
subscribes to the TX notification, then sends commands and prints the replies.

Read-only validation (default, touches nothing):
    python _ble_prov_test.py

Complete a real provisioning in one command (writes SSID + password, then C):
    python _ble_prov_test.py --write "S:Xiaomi 1500" --write "P:热点密码" --commit

Sequence used: S:<ssid> -> P:<password> -> C(提交) -> ?(查状态)
Replies: OK:ssid / OK:pass / OK:applied / ST:idle|connecting|connected:<ip> / ERR:*
"""

import asyncio
import sys
import time

from bleak import BleakClient, BleakScanner

NAME_PREFIX = "FoloPassport"
SVC = "6e400001-b5a3-f393-e0a9-e50e24dcca9e"
RX = "6e400002-b5a3-f393-e0a9-e50e24dcca9e"
TX = "6e400003-b5a3-f393-e0a9-e50e24dcca9e"

extra_writes: list[str] = []
do_commit = False
args = sys.argv[1:]
for i, a in enumerate(args):
    if a == "--write" and i + 1 < len(args):
        extra_writes.append(args[i + 1])
    if a == "--commit":
        do_commit = True

received: list[str] = []


def on_notify(_handle, data: bytearray) -> None:
    txt = data.decode("utf-8", "replace")
    received.append(txt)
    print(f"  ◀ 通知: {txt}", flush=True)


async def main() -> int:
    print(f"扫描 BLE 设备(按名称前缀 {NAME_PREFIX} 过滤,最多 12 秒)…", flush=True)
    target = None
    t0 = time.time()
    while time.time() - t0 < 12 and target is None:
        found = await BleakScanner.discover(timeout=6.0, return_adv=True)
        named = []
        for dev, adv in found.values():
            nm = dev.name or adv.local_name or ""
            if nm:
                named.append(f"{nm} [{dev.address}] rssi={adv.rssi}")
            if nm.startswith(NAME_PREFIX):
                target = dev
        print(f"  本轮发现 {len(found)} 个设备,其中有名称的 {len(named)} 个:")
        for n in named[:8]:
            print("    -", n)
        if target:
            break

    if target is None:
        print(f"✗ 未发现以 {NAME_PREFIX} 开头的设备。")
        print("  请确认:①工牌已上电;②处于未配网状态(此时才开放可连接广播);③距离较近。")
        return 2

    print(f"✓ 找到目标: {target.name} [{target.address}]", flush=True)

    async with BleakClient(target, timeout=20.0) as client:
        print(f"✓ 已连接 (MTU 协商由协议栈处理)", flush=True)
        print("已发现的服务:")
        for s in client.services:
            print("  -", s.uuid)
            for c in s.characteristics:
                print(f"      · {c.uuid}  {c.properties}")

        if not client.services.get_characteristic(TX):
            print("✗ 未找到 TX 通知特征 —— 固件侧服务未注册成功?")
            return 1

        await client.start_notify(TX, on_notify)
        print("✓ 已订阅 TX 通知", flush=True)

        async def send(cmd: str) -> None:
            await client.write_gatt_char(RX, cmd.encode(), response=True)
            print(f"  ▶ 发送: {cmd[:4]}{'…' if len(cmd) > 4 else ''} ({len(cmd)} 字节)", flush=True)
            await asyncio.sleep(1.2)

        await send("?")
        for w in extra_writes:
            await send(w)
        if do_commit:
            await send("C")
            # 提交后等设备连接热点,再查一次状态确认结果
            await asyncio.sleep(6.0)
            await send("?")
        await asyncio.sleep(2.0)
        await client.stop_notify(TX)

    print()
    print("=== 判定 ===")
    ok = any(r.startswith("ST:") for r in received)
    print("  PASS  GATT 配网服务可用且能收发" if ok else "  FAIL  未收到 ST: 状态回执")
    print("  收到的回执:", received if received else "(无)")
    return 0 if ok else 1


sys.exit(asyncio.run(main()))
