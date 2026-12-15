"""Stand in for the Raspberry Pi: send simulated people to a transmitter running the PI firmware.

Usage: python send_sim_people.py /dev/cu.usbmodemXXXX
People 1-4 stand 1, 2, 3 and 4 m ahead of the car's start and walk back and forth
across its line (y from -1 m to +1 m) at 0.5 m/s. Ctrl+C to stop.
"""
import struct
import sys
import time

import serial


def message(frame, people):
    payload = struct.pack("<HB", frame % 65536, len(people))
    for pid, x, y, vx, vy in people:
        payload += struct.pack("<B4h", pid, x, y, vx, vy)
    check = 0
    for b in payload:
        check ^= b
    return bytes([0xA5, 0x5A, 1, len(payload)]) + payload + bytes([check])


def people_at(t):
    out = []
    for pid in range(1, 5):
        phase = (t * 50 + pid * 50) % 400          # cm travelled along a 4 m round trip
        if phase < 200:
            y, vy = phase - 100, 50                # walking left
        else:
            y, vy = 300 - phase, -50               # walking right
        out.append((pid, 100 * pid, int(y), 0, vy))
    return out


port = serial.Serial()
port.port = sys.argv[1]
port.baudrate = 115200
port.timeout = 0
port.dtr = False  # don't reset the ESP32
port.rts = False
port.open()

start = time.time()
frame = 0
sent = 0
log = b""
last_report = start
while True:
    frame += 1
    now = time.time() - start
    port.write(message(frame, people_at(now)))
    log += port.read(65536)
    if time.time() - last_report >= 1:
        last_report = time.time()
        radio = log.count(b"result=SENT")
        log = log[-300:]
        print(f"{now:6.0f} s  frame {frame}  sent by radio in last second: {radio}  "
              + "  ".join(f"#{p}({x/100:.0f}, {y/100:+.2f})" for p, x, y, _, _ in people_at(now)),
              flush=True)
    time.sleep(0.055)
