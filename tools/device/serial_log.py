"""Capture boot logs from the badge on COM3 (115200 8N1).

Resets the device via RTS/DTR, then streams everything the firmware prints
for ~18 seconds so we can see exactly where startup stops.
"""

import time

import serial

PORT = "COM3"

ser = serial.Serial(PORT, 115200, timeout=1)
# ESP32-C3 USB-Serial-JTAG: 拉低 RTS/DTR 序列触发复位
ser.dtr = False
ser.rts = True
time.sleep(0.1)
ser.rts = False
ser.setDTR(True)
time.sleep(0.1)
ser.setDTR(False)

deadline = time.time() + 18
buf = b""
while time.time() < deadline:
    chunk = ser.read(512)
    if chunk:
        buf += chunk
        deadline = time.time() + 3  # 有输出就顺延,直到静默 3 秒
ser.close()

text = buf.decode("utf-8", errors="replace")
print(text[-4000:] if len(text) > 4000 else text)
print("=== TOTAL BYTES:", len(buf))
