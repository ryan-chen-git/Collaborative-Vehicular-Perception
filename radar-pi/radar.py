"""Talks to the IWR6843ISK running TI's mmWave demo: sends the config, starts it, reads points, always stops it."""
import math
import re
import struct
import time
from collections import namedtuple

MAGIC = bytes([2, 1, 4, 3, 6, 5, 8, 7])
HEADER = 40
MAX_FRAME = 32768          # a real frame is around 1 kB, so anything bigger is garbage

# x is to the radar's right and y is straight ahead in meters, v is m/s (negative = coming closer), snr in dB
Point = namedtuple("Point", "x y z v snr")
# a person tracked on the radar chip by TI's people tracking firmware, same axes, m, m/s and m/s^2, conf is 0 to 1
Track = namedtuple("Track", "id x y z vx vy vz ax ay az conf")


class Frame(tuple):
    """(frame number, points) like before, plus what the people tracking firmware adds: tracks, which track each
    point belongs to (owners), and each track's (lowest, highest) z. ti is True for that firmware."""

    def __new__(cls, num, points, tracks=(), owners=(), heights=None, ti=False):
        f = tuple.__new__(cls, (num, points))
        f.tracks, f.owners, f.heights, f.ti = list(tracks), list(owners), dict(heights or {}), ti
        return f


class RadarError(Exception):
    pass


class FrameParser:
    """I feed it whatever bytes arrive and it gives back the complete frames as (frame number, points)."""

    def __init__(self):
        self.buf = bytearray()
        self.bad = 0

    def feed(self, data):
        self.buf += data
        frames = []
        while True:
            i = self.buf.find(MAGIC)
            if i < 0:
                # the start of the next frame could be split across reads, so i keep the last few bytes
                del self.buf[:max(0, len(self.buf) - (len(MAGIC) - 1))]
                return frames
            del self.buf[:i]
            if len(self.buf) < HEADER:
                return frames
            length, num, nobj, ntlv = (struct.unpack_from("<I", self.buf, o)[0] for o in (12, 20, 28, 32))
            if not HEADER <= length <= MAX_FRAME:
                self.bad += 1
                del self.buf[:len(MAGIC)]
                continue
            if len(self.buf) < length:
                # if bytes got lost, the next frame starts inside this one and waiting would eat it too
                j = self.buf.find(MAGIC, len(MAGIC))
                if j < 0:
                    return frames
                self.bad += 1
                del self.buf[:j]
                continue
            frame = bytes(self.buf[:length])
            decoded = self._decode(frame, num, nobj, ntlv)
            if decoded is None:
                self.bad += 1
                del self.buf[:len(MAGIC)]
                continue
            del self.buf[:length]
            frames.append(decoded)

    @staticmethod
    def _decode(frame, num, nobj, ntlv):
        p, xyz, side, pts = HEADER, [], [], None
        tracks, owners, heights = [], [], {}
        for _ in range(ntlv):
            if p + 8 > len(frame):
                return None
            kind, n = struct.unpack_from("<2I", frame, p)
            p += 8
            if p + n > len(frame):
                return None
            body = frame[p:p + n]
            if kind == 1:            # out-of-box demo: x y z v
                xyz = list(struct.iter_unpack("<4f", body[:n - n % 16]))
            elif kind == 7:          # out-of-box demo: snr and noise in 0.1 dB
                side = list(struct.iter_unpack("<2h", body[:n - n % 4]))
            elif kind == 1020:       # people tracking: compressed points, 5 scale factors then 8 bytes a point
                if n < 20:
                    return None
                eu, au, du, ru, su = struct.unpack_from("<5f", body)
                pts = []
                for el, az, dop, rng, snr in struct.iter_unpack("<2bh2H", body[20:20 + (n - 20) // 8 * 8]):
                    # same conversion as TI's visualizer: azimuth from straight ahead, elevation up from level
                    r, a, e, s = rng * ru, az * au, el * eu, snr * su
                    pts.append(Point(r * math.sin(a) * math.cos(e), r * math.cos(a) * math.cos(e), r * math.sin(e),
                                     dop * du, 10 * math.log10(s) if s > 0 else 0.0))
            elif kind == 1010:       # people tracking: one 112 byte target per tracked person
                for t in struct.iter_unpack("<I27f", body[:n - n % 112]):
                    tracks.append(Track(t[0], *t[1:10], t[27]))
            elif kind == 1011:       # people tracking: which track each point went to
                owners = list(body)
            elif kind == 1012:       # people tracking: id, highest z, lowest z
                for tid, hi, lo in struct.iter_unpack("<I2f", body[:n - n % 12]):
                    heights[tid] = (lo, hi)
            p += n
        ti = pts is not None
        if not ti:
            if len(xyz) != nobj:
                return None
            pts = [Point(*q, snr=side[k][0] / 10 if k < len(side) else 0.0) for k, q in enumerate(xyz)]
        pts = [q for q in pts if all(math.isfinite(a) for a in q)]
        if not all(math.isfinite(a) for t in tracks for a in t[1:]):
            return None
        return Frame(num, pts, tracks, owners, heights, ti)


def read_cfg(path, seconds=0):
    """The commands in the cfg file without comments. seconds > 0 makes the radar stop by itself after that long."""
    lines = []
    with open(path) as f:
        for line in f:
            line = line.strip()
            if not line or line.startswith("%"):
                continue
            w = line.split()
            if w[0] == "calibData" and w[1:3] != ["0", "0"]:
                raise RadarError("calibData would touch the radar's flash, not sending it: " + line)
            if w[0] == "sensorStart":
                continue
            if w[0] == "frameCfg" and seconds > 0:
                w[4] = str(max(1, int(round(seconds * 1000 / float(w[5])))))
                line = " ".join(w)
            lines.append(line)
    return lines


def frame_period(path):
    """Seconds per frame from the cfg's frameCfg line."""
    with open(path) as f:
        for line in f:
            w = line.split()
            if w and w[0] == "frameCfg":
                return float(w[5]) / 1000
    return 0.1


def find_ports():
    """(command port, data port) of the radar's CP2105 USB chip."""
    from serial.tools import list_ports
    cmd = data = None
    for p in list_ports.comports():
        if (p.vid, p.pid) != (0x10C4, 0xEA70):
            continue
        name = ((p.interface or "") + " " + (p.description or "")).lower()
        if "enhanced" in name or (p.location or "").endswith(".0"):
            cmd = p.device
        elif "standard" in name or (p.location or "").endswith(".1"):
            data = p.device
    if not cmd or not data:
        raise RadarError("can't find the radar, is it plugged in with the good cable?")
    return cmd, data


class Radar:
    PROMPT = "mmwDemo:/>"

    def __init__(self, cmd=None, data=None):
        import serial
        if not cmd or not data:
            cmd, data = find_ports()
        self.cmd = serial.Serial(cmd, 115200, timeout=0.05, write_timeout=1)
        try:
            self.data = serial.Serial(data, 921600, timeout=0.05)
        except Exception:
            self.cmd.close()
            raise
        self.parser = FrameParser()
        self.started = False

    def send(self, line, wait=2.0):
        self.cmd.reset_input_buffer()
        self.cmd.write((line + "\n").encode())
        reply, end = "", time.monotonic() + wait
        while time.monotonic() < end:
            reply += self.cmd.read(self.cmd.in_waiting or 1).decode("ascii", "replace")
            if reply.rstrip().endswith(self.PROMPT):
                break
        return reply

    def reset(self, wait=8.0):
        """TI's people firmware can't take a new config after it has run once (a known issue in their release notes),
        so i restart it with its own resetDevice command instead of unplugging it."""
        self.cmd.reset_input_buffer()
        self.cmd.write(b"resetDevice\n")
        time.sleep(1.5)            # the old firmware can still answer for a moment before it reboots
        end = time.monotonic() + wait
        while time.monotonic() < end:
            if self.send("", wait=0.5).rstrip().endswith(self.PROMPT):
                return
        raise RadarError("the radar didn't come back after resetDevice, unplug it and plug it back in")

    def start(self, cfg_lines):
        if any(line.startswith("trackingCfg") for line in cfg_lines):
            self.reset()
        for line in cfg_lines:
            reply = self.send(line)
            if not re.search(r"\bDone\b", reply):
                raise RadarError("the radar didn't accept '%s': %s" % (line, reply.strip() or "no reply"))
        self.data.reset_input_buffer()
        # i set this before sending, because if anything goes wrong from here i want stop() to still run
        self.started = True
        reply = self.send("sensorStart", wait=5.0)
        if not re.search(r"\bDone\b", reply):
            # 12-10: TI's people firmware hung right here when i started it a second time without a restart
            raise RadarError("the radar didn't start: %s. unplug it, plug it back in and try again"
                             % (reply.strip() or "no reply (if it dropped off USB, it's the cable)"))

    def frames(self, record=None, stall=3.0):
        """Yields (frame number, points) forever. Raises if the radar goes quiet, so i don't keep trusting old tracks."""
        last = time.monotonic()
        while True:
            b = self.data.read(self.data.in_waiting or 1)
            if record:
                record.write(b)
            for f in self.parser.feed(b):
                last = time.monotonic()
                yield f
            if time.monotonic() - last > stall:
                raise RadarError("no data from the radar for %.0f s" % stall)

    def stop(self):
        """True if the radar confirmed it stopped."""
        if not self.started:
            return True
        for _ in range(3):
            try:
                if re.search(r"\bDone\b", self.send("sensorStop", wait=2.0)):
                    self.started = False
                    return True
            except Exception:
                break          # the port is gone, so there is nobody to send it to
        return False

    def close(self):
        try:
            return self.stop()
        finally:
            for p in (self.cmd, self.data):
                try:
                    p.close()
                except Exception:
                    pass


def replay(path, chunk=512):
    """The same frames from a recorded file, so i can work on the tracker without the radar."""
    parser = FrameParser()
    with open(path, "rb") as f:
        while True:
            b = f.read(chunk)
            if not b:
                return
            for fr in parser.feed(b):
                yield fr
