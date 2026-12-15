"""Sends the tracked people to the transmitter ESP32 over USB, in the format from docs/esp32_message_format.md."""
import queue
import struct
import sys
import threading
import time

MAX_PEOPLE = 6


def s16(v):
    """m to cm (or m/s to cm/s) that fits in 2 bytes."""
    return max(-32768, min(32767, int(round(v * 100))))


def pack(num, people):
    # if there are too many i keep the closest ones
    people = sorted(people, key=lambda p: p.get("range", 0))[:MAX_PEOPLE]
    body = struct.pack("<HB", num & 0xFFFF, len(people))
    for p in people:
        body += struct.pack("<B4h", p["id"] & 0xFF, s16(p["x"]), s16(p["y"]), s16(p["vx"]), s16(p["vy"]))
    check = 0
    for b in body:
        check ^= b
    return b"\xA5\x5A\x01" + bytes([len(body)]) + body + bytes([check])


class Sender:
    """Writes from its own thread, so an unplugged or slow ESP32 can't make me miss radar data."""

    def __init__(self, port, log=None):
        self.port, self.log, self.sent = port, log, 0
        self.box = queue.Queue(5)
        threading.Thread(target=self.run, daemon=True).start()

    def send(self, num, people):
        msg = pack(num, people)
        while True:
            try:
                return self.box.put_nowait(msg)
            except queue.Full:
                try:
                    self.box.get_nowait()      # old positions are useless, drop the oldest
                except queue.Empty:
                    pass

    def run(self):
        import serial
        s, told = None, False
        while True:
            try:
                if s is None:
                    s = serial.Serial(self.port, 115200, timeout=0, write_timeout=0.5)
                    print("sending to the ESP32 on " + self.port, file=sys.stderr, flush=True)
                    told = False
                try:
                    s.write(self.box.get(timeout=0.02))
                    self.sent += 1
                except queue.Empty:
                    pass
                heard = s.read(4096)           # what it prints, it has to be read or its usb fills up
                if heard and self.log:
                    self.log.write(heard)
                    self.log.flush()
            except (OSError, serial.SerialException) as e:
                if not told:
                    print("can't reach the ESP32 on %s (%s), still trying" % (self.port, e), file=sys.stderr, flush=True)
                    told = True
                if s:
                    s.close()
                s = None
                time.sleep(1)
