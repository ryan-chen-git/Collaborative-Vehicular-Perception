"""python3 test.py (no radar needed). The fake radar part only runs on Linux and on the Pi."""
import json
import math
import os
import random
import signal
import struct
import subprocess
import sys
import tempfile
import threading
import time
import unittest

import esp32
import radar
import tracker

HERE = os.path.dirname(os.path.abspath(__file__))
WALK, EMPTY = (os.path.join(HERE, "recordings", f) for f in ("walking_15s.bin", "nobody_moving_6s.bin"))


def raw(path):
    with open(path, "rb") as f:
        return f.read()


def pack(num, points, length=None):
    body = struct.pack("<2I", 1, 16 * len(points)) + b"".join(struct.pack("<4f", *p[:4]) for p in points)
    body += struct.pack("<2I", 7, 4 * len(points)) + b"".join(struct.pack("<2h", int(p[4] * 10), 300) for p in points)
    n = radar.HEADER + len(body) if length is None else length
    return radar.MAGIC + struct.pack("<8I", 0x3050004, n, 0xA6843, num, 0, len(points), 2, 0) + body


def person_points(rng, x, y, vx, vy, n=2, seen=0.85):
    """What the radar would give for someone here: noisy, in speed steps, and nothing when they barely move."""
    r = math.hypot(x, y)
    if rng.random() > seen:
        return []
    out = []
    for _ in range(max(1, int(rng.gauss(n, 1)))):
        v = round((x * vx + y * vy) / r * rng.uniform(0.7, 1.05) / 0.15) * 0.15
        if abs(v) >= 0.1:
            out.append(radar.Point(x + rng.gauss(0, 0.1), y + rng.gauss(0, 0.12), rng.gauss(0, 0.1), v, rng.uniform(12, 22)))
    return out


def simulate(seed, paths, frames, noise=0.0):
    """paths are functions of time giving (x, y, vx, vy) or None. Returns [(frame, people)]."""
    rng, t, out = random.Random(seed), tracker.Tracker(), []
    for k in range(1, frames + 1):
        pts = [p for f in paths for s in [f(k * 0.1)] if s for p in person_points(rng, *s)]
        if rng.random() < noise:
            pts.append(radar.Point(rng.uniform(-3, 3), rng.uniform(1, 6), 0, rng.choice([-1, 1]) * rng.uniform(.15, 1.2), 12))
        out.append((k, t.step(k, pts)))
    return out


def ids(rows):
    return {p["id"] for _, r in rows for p in r}


class Parser(unittest.TestCase):
    def test_chunks(self):
        whole = list(radar.replay(WALK, 10 ** 6))
        self.assertEqual(len(whole), 150)
        for c in (1, 13, 512):
            self.assertEqual(list(radar.replay(WALK, c)), whole)

    def test_lost_bytes(self):
        data = raw(WALK)
        rng = random.Random(1)
        for _ in range(40):
            i, n = rng.randrange(2000, len(data) - 4000), rng.randrange(1, 300)
            got = radar.FrameParser().feed(data[:i] + data[i + n:])
            self.assertGreaterEqual(len(got), 147)
            self.assertEqual(got[-1][0], 150)

    def test_flipped_bytes(self):
        data = raw(WALK)
        rng = random.Random(2)
        for _ in range(200):
            d = bytearray(data)
            for _ in range(5):
                d[rng.randrange(len(d))] = rng.randrange(256)
            got = radar.FrameParser().feed(bytes(d))
            self.assertGreaterEqual(len(got), 144)
            self.assertTrue(all(math.isfinite(v) for _, ps in got for p in ps for v in p))

    def test_garbage(self):
        rng = random.Random(3)
        p = radar.FrameParser()
        for _ in range(300):
            p.feed(bytes(rng.randrange(256) for _ in range(500)))
        self.assertLess(len(p.buf), radar.MAX_FRAME * 2)
        good = pack(7, [(0, 2, 0, 1, 15)])
        self.assertEqual([n for n, _ in p.feed(good + pack(8, []) + pack(9, [], length=10 ** 9) + good)], [7, 8, 7])

    def test_nan(self):
        (_, pts), = radar.FrameParser().feed(pack(1, [(float("nan"), 1, 0, 1, 15), (0, 2, 0, 1, 15)]))
        self.assertEqual(len(pts), 1)


class Cfg(unittest.TestCase):
    def test_flash_is_refused(self):
        with tempfile.NamedTemporaryFile("w", suffix=".cfg", delete=False) as f:
            f.write("sensorStop\ncalibData 1 0 0x1F0000\n")
        try:
            self.assertRaises(radar.RadarError, radar.read_cfg, f.name)
        finally:
            os.unlink(f.name)

    def test_seconds(self):
        c = radar.read_cfg(os.path.join(HERE, "walk.cfg"), 15)
        self.assertIn("frameCfg 0 2 32 150 100 1 0", c)
        self.assertFalse([x for x in c if "sensorStart" in x or x.startswith("%")])

    def test_people_cfg(self):
        # TI's file ends in sensorStart and runs at 55 ms, so 15 s is 273 frames
        c = radar.read_cfg(os.path.join(HERE, "people.cfg"), 15)
        self.assertIn("frameCfg 0 2 96 273 55.00 1 0", c)
        self.assertFalse([x for x in c if "sensorStart" in x or x.startswith("%")])
        self.assertAlmostEqual(radar.frame_period(os.path.join(HERE, "people.cfg")), 0.055)


def pack_ti(num, pts, tracks, owners, heights):
    """A frame from TI's people tracking firmware, laid out like its implementation guide and parseTLVs.py."""
    p1020 = struct.pack("<5f", 0.01, 0.01, 0.1, 0.025, 0.04) + b"".join(struct.pack("<2bh2H", *q) for q in pts)
    p1010 = b"".join(struct.pack("<I27f", t[0], *t[1:10], *([0.5] * 16), 3.0, t[10]) for t in tracks)
    p1012 = b"".join(struct.pack("<I2f", tid, hi, lo) for tid, hi, lo in heights)
    body = b"".join(struct.pack("<2I", k, len(v)) + v
                    for k, v in ((1020, p1020), (1010, p1010), (1011, bytes(owners)), (1012, p1012)))
    return radar.MAGIC + struct.pack("<8I", 0x3050004, radar.HEADER + len(body), 0xA6843, num, 0, len(pts), 4, 0) + body


class PeopleFirmware(unittest.TestCase):
    def setUp(self):
        # one point straight ahead at 2 m, one off to the side and up, one track, and its height
        self.data = pack_ti(7, [(0, 0, -10, 80, 250), (10, 52, 5, 120, 100)],
                            [(3, 0.5, 2.0, 1.0, 0.1, -0.8, 0.0, 0, 0, 0, 0.9)], [3, 255], [(3, 1.7, 0.2)])

    def test_decode(self):
        p = radar.FrameParser()
        (f,) = p.feed(self.data)
        num, pts = f
        self.assertEqual(num, 7)
        self.assertTrue(f.ti)
        a = pts[0]
        self.assertAlmostEqual(a.x, 0, places=4)
        self.assertAlmostEqual(a.y, 2.0, places=4)
        self.assertAlmostEqual(a.z, 0, places=4)
        self.assertAlmostEqual(a.v, -1.0, places=4)
        self.assertAlmostEqual(a.snr, 10.0, places=3)       # 250 * 0.04 = 10 times = 10 dB
        b = pts[1]
        r, az, el = 3.0, 0.52, 0.1
        self.assertAlmostEqual(b.x, r * math.sin(az) * math.cos(el), places=4)
        self.assertAlmostEqual(b.y, r * math.cos(az) * math.cos(el), places=4)
        self.assertAlmostEqual(b.z, r * math.sin(el), places=4)
        (t,) = f.tracks
        self.assertEqual((t.id, t.x, t.y, t.vy), (3, 0.5, 2.0, -0.800000011920929))
        self.assertAlmostEqual(t.conf, 0.9, places=5)
        self.assertEqual(f.owners, [3, 255])
        self.assertAlmostEqual(f.heights[3][1], 1.7, places=5)

    def test_split_and_damage(self):
        # arriving a few bytes at a time still works, and a cut frame is skipped like with the old firmware
        p = radar.FrameParser()
        out = [f for i in range(0, len(self.data), 5) for f in p.feed(self.data[i:i + 5])]
        self.assertEqual(len(out), 1)
        p = radar.FrameParser()
        out = p.feed(self.data[:60] + self.data)
        self.assertEqual([f[0] for f in out], [7])

    def test_run_reports_ti_tracks(self):
        import run
        f = radar.FrameParser().feed(self.data)[0]
        (person,) = run.ti_people(f, tracker.Mount())
        self.assertEqual(person["id"], 3)
        self.assertAlmostEqual(person["x"], 0.5, places=4)
        self.assertAlmostEqual(person["y"], 2.0, places=4)
        self.assertAlmostEqual(person["speed"], math.hypot(0.1, -0.8), places=4)
        self.assertEqual(person["points"], 1)
        self.assertAlmostEqual(person["height"], 1.7, places=5)


class Recordings(unittest.TestCase):
    def test_walking(self):
        t = tracker.Tracker()
        rows = [(n, t.step(n, p)) for n, p in radar.replay(WALK)]
        self.assertEqual(ids(rows), {1})
        self.assertGreaterEqual(sum(bool(r) for _, r in rows), 145)
        rng = [p["range"] for _, r in rows for p in r]
        self.assertTrue(0.4 < min(rng) < 1.0 and 1.9 < max(rng) < 2.6)

    def test_nobody(self):
        t = tracker.Tracker()
        self.assertFalse(any(t.step(n, p) for n, p in radar.replay(EMPTY)))

    def test_tilt_changes_nothing(self):
        a = math.radians(40)
        t, u = tracker.Tracker(), tracker.Tracker()
        for n, ps in radar.replay(WALK):
            q = [radar.Point(p.x, p.y * math.cos(a) - p.z * math.sin(a), p.y * math.sin(a) + p.z * math.cos(a), p.v, p.snr)
                 for p in ps]
            for s, r in zip(t.step(n, ps), u.step(n, q)):
                self.assertAlmostEqual(s["x"], r["x"], places=3)
                self.assertAlmostEqual(s["y"], r["y"], places=3)


class People(unittest.TestCase):
    def most(self, ok, total, share=0.95):
        self.assertGreaterEqual(ok, share * total, "%d of %d" % (ok, total))

    def test_walks_in(self):
        def path(t):
            return (0.3, 5.5 - 1.3 * t, 0, -1.3) if t < 3.6 else None
        good = 0
        for s in range(100):
            rows = simulate(s, [path], 36)
            p = rows[29][1]
            good += len(ids(rows)) == 1 and len(p) == 1 and math.hypot(p[0]["x"] - .3, p[0]["y"] - 1.6) < 0.3 \
                and abs(p[0]["speed"] - 1.3) < 0.35 and p[0]["vy"] < 0
        self.most(good, 100)

    def test_stops_then_goes(self):
        def path(t):
            if t < 2:
                return 0, 4 - t, 0, -1
            return (0, 2, 0, 0) if t < 5 else (0, 2 - .8 * (t - 5), 0, -.8)
        good = 0
        for s in range(100):
            rows = simulate(s, [path], 65)
            p = rows[44][1]
            good += ids(rows) == {1} and len(p) == 1 and p[0]["state"] == "stopped" and abs(p[0]["y"] - 2) < 0.35 \
                and p[0]["speed"] == 0
        self.most(good, 100)

    def test_crosses_the_road(self):
        # in the middle they're moving sideways, so the radar sees almost no speed
        def path(t):
            return -2.2 + 1.2 * t, 2.2, 1.2, 0
        good = 0
        for s in range(100):
            rows = simulate(s, [path], 34)
            p = rows[-1][1]
            good += len(ids(rows)) == 1 and len(p) == 1 and math.hypot(p[0]["x"] - 1.88, p[0]["y"] - 2.2) < 0.4 and p[0]["vx"] > 0
        self.most(good, 100)

    def test_gone_is_forgotten(self):
        rows = simulate(5, [lambda t: (0, 4 - t, 0, -1) if t < 2 else None], 80)
        self.assertTrue(rows[40][1])
        self.assertFalse(rows[-1][1])

    def test_two_people(self):
        good = 0
        for s in range(100):
            rows = simulate(s, [lambda t: (-1, 5 - t, 0, -1), lambda t: (1, 1.5 + t, 0, 1)], 30)
            good += len(ids(rows)) == 2 and len(rows[-1][1]) == 2
        self.most(good, 100)

    def test_noise_is_nobody(self):
        false = sum(len(ids(simulate(s, [], 300, noise=0.5))) for s in range(40))
        self.assertLessEqual(false, 2, "%d false people in 20 minutes" % false)

    def test_echo_is_not_a_person(self):
        good = 0
        for s in range(100):
            rng, t, seen = random.Random(s), tracker.Tracker(), set()
            for k in range(1, 41):
                y = 4 - 0.08 * k
                pts = person_points(rng, 0, y, 0, -0.8)
                if pts and rng.random() < 0.6:
                    pts.append(radar.Point(rng.gauss(0, .15), y + 1.4 + rng.gauss(0, .1), 0, -0.6, 11))
                seen |= {p["id"] for p in t.step(k, pts)}
            good += len(seen) == 1
        self.most(good, 100)

    def test_lost_frames(self):
        rng, t, seen = random.Random(1), tracker.Tracker(), set()
        for k in range(1, 40):
            if k % 5 in (3, 4):
                continue
            out = t.step(k, person_points(rng, 0, 5 - 0.1 * k, 0, -1.0, seen=1))
            seen |= {p["id"] for p in out}
        self.assertEqual(seen, {1})
        self.assertAlmostEqual(out[0]["y"], 1.1, delta=0.35)

    def test_radar_restart(self):
        rng, t = random.Random(1), tracker.Tracker()
        for k in range(1, 20):
            a = t.step(k, person_points(rng, 0, 5 - 0.1 * k, 0, -1.0, seen=1))
        self.assertTrue(a)
        self.assertFalse(t.step(1, []))


class Road(unittest.TestCase):
    def test_mount(self):
        for heading, want in ((90, (1, 2)), (0, (2, -1)), (180, (-2, 1)), (-90, (-1, -2))):
            x, y = tracker.Mount(0, 0, heading).point(1, 2)
            self.assertAlmostEqual(x, want[0])
            self.assertAlmostEqual(y, want[1])
        self.assertEqual(tracker.Mount(3, -1, 90).point(0, 2), (3 + 2 * tracker.Mount().c, 1.0))


class FakeRadar:
    """Pretends to be the radar on two fake serial ports."""

    def __init__(self, reject=None, mute_start=False, stall=None, ignore_stop=False):
        self.reject, self.mute_start, self.stall, self.ignore_stop = reject, mute_start, stall, ignore_stop
        self.cm, c = os.openpty()
        self.dm, d = os.openpty()
        import tty
        for f in (c, d):
            tty.setraw(f)
        self.keep, self.ports = (c, d), (os.ttyname(c), os.ttyname(d))
        self.lines, self.running, self.alive = [], False, True
        self.frames = [pack(n, ps) for n, ps in radar.replay(WALK)]
        for f in (self._cli, self._data):
            threading.Thread(target=f, daemon=True).start()

    def _cli(self):
        buf = b""
        while self.alive:
            try:
                buf += os.read(self.cm, 1024)
            except OSError:
                return
            while b"\n" in buf:
                line, buf = buf.split(b"\n", 1)
                line = line.decode().strip()
                self.lines.append(line)
                ok = not (self.reject and line.startswith(self.reject))
                if line == "sensorStart" and self.mute_start:
                    self.running = True
                    continue
                if line == "sensorStop" and self.ignore_stop and self.running:
                    continue
                if line in ("sensorStart", "sensorStop") and ok:
                    self.running = line == "sensorStart"
                os.write(self.cm, (line + "\r\n" + ("Done" if ok else "Error -1") + "\r\nmmwDemo:/>").encode())

    def _data(self):
        k = 0
        while self.alive:
            if self.running and (self.stall is None or k < self.stall):
                os.write(self.dm, self.frames[k % 150][:20] + struct.pack("<I", k + 1) + self.frames[k % 150][24:])
                k += 1
            time.sleep(0.01)

    def close(self):
        self.alive = False


@unittest.skipUnless(hasattr(os, "openpty"), "needs linux")
class Running(unittest.TestCase):
    def go(self, fake, *args, after=None, sig=None, timeout=40):
        p = subprocess.Popen([sys.executable, os.path.join(HERE, "run.py"), "--ports", *fake.ports, *args],
                             stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
        out = []
        th = threading.Thread(target=lambda: out.extend(p.stdout), daemon=True)
        th.start()
        try:
            if sig:
                end = time.time() + 20
                while len(out) < after and time.time() < end:
                    time.sleep(0.02)
                p.send_signal(sig)
            code = p.wait(timeout=timeout)
            th.join(2)
            return code, out, p.stderr.read()
        finally:
            if p.poll() is None:
                p.kill()
            p.stderr.close()
            p.stdout.close()
            fake.close()

    def test_stops_by_itself(self):
        f = FakeRadar()
        with tempfile.TemporaryDirectory() as d:
            rec = os.path.join(d, "r.bin")
            code, out, err = self.go(f, "--seconds", "3", "--json", "--record", rec)
            self.assertEqual((code, f.running, f.lines[-1]), (0, False, "sensorStop"), err)
            self.assertEqual(len(out), 30)
            self.assertEqual(len(json.loads(out[-1])["people"]), 1)
            self.assertGreaterEqual(len(list(radar.replay(rec))), 30)
        self.assertEqual(f.lines[:-1], radar.read_cfg(os.path.join(HERE, "walk.cfg"), 3) + ["sensorStart"])

    def test_signals_stop_the_radar(self):
        for s in (signal.SIGINT, signal.SIGTERM, signal.SIGHUP):
            f = FakeRadar()
            code, out, err = self.go(f, after=25, sig=s)
            self.assertEqual((code, f.running, f.lines[-1]), (0, False, "sensorStop"), (s, err))
            self.assertIn("radar stopped", err)

    def test_signal_during_setup(self):
        # the radar hasn't started yet here, so there must be no sensorStart after i quit
        f = FakeRadar()
        p = subprocess.Popen([sys.executable, os.path.join(HERE, "run.py"), "--ports", *f.ports],
                             stdout=subprocess.DEVNULL, stderr=subprocess.PIPE, text=True)
        while len(f.lines) < 8:
            time.sleep(0.002)
        p.send_signal(signal.SIGINT)
        p.wait(timeout=20)
        p.stderr.close()
        time.sleep(0.2)
        f.close()
        self.assertFalse(f.running)

    def test_sends_people_to_the_esp32(self):
        import tty
        f = FakeRadar()
        m, sl = os.openpty()
        tty.setraw(sl)
        got = []
        threading.Thread(target=lambda: [got.append(os.read(m, 4096)) for _ in iter(int, 1)], daemon=True).start()
        code, out, err = self.go(f, "--seconds", "3", "--json", "--send", os.ttyname(sl))
        self.assertEqual(code, 0, err)
        time.sleep(0.3)
        b, msgs = b"".join(got), []
        while b:
            self.assertEqual(b[:3], b"\xA5\x5A\x01")
            n = b[3]
            body, check = b[4:4 + n], 0
            for x in body:
                check ^= x
            self.assertEqual((check, n), (b[4 + n], 3 + 9 * body[2]))
            msgs.append((struct.unpack_from("<H", body)[0], [struct.unpack_from("<B4h", body, 3 + 9 * i) for i in range(body[2])]))
            b = b[5 + n:]
        self.assertGreaterEqual(len(msgs), 28)
        num, sent = msgs[-1]
        said = json.loads(out[num - 1])["people"]
        self.assertEqual([q[0] for q in sent], [q["id"] for q in said])
        self.assertAlmostEqual(sent[0][1] / 100, said[0]["x"], delta=0.006)
        self.assertAlmostEqual(sent[0][4] / 100, said[0]["vy"], delta=0.006)

    def test_rejected_setting(self):
        f = FakeRadar(reject="cfarCfg")
        code, _, err = self.go(f)
        self.assertEqual(code, 1)
        self.assertNotIn("sensorStart", f.lines)
        self.assertIn("cfarCfg", err)

    def test_start_without_reply(self):
        f = FakeRadar(mute_start=True)
        code, _, err = self.go(f)
        self.assertEqual((code, f.running, f.lines[-1]), (1, False, "sensorStop"), err)

    def test_data_stops_coming(self):
        f = FakeRadar(stall=20)
        code, out, err = self.go(f)
        self.assertEqual((code, f.running, len(out)), (1, False, 20), err)
        self.assertIn("no data", err)

    def test_people_firmware_gets_reset_first(self):
        f = FakeRadar()
        code, out, err = self.go(f, "--cfg", os.path.join(HERE, "people.cfg"), "--seconds", "1")
        self.assertEqual((code, f.running, f.lines[0]), (0, False, "resetDevice"), err)
        self.assertEqual(f.lines.count("resetDevice"), 1)

    def test_last_frames_lost(self):
        # 3 s = 30 frames, the fake goes quiet after 28, like when the final frame gets damaged on the way
        f = FakeRadar(stall=28)
        code, out, err = self.go(f, "--seconds", "3")
        self.assertEqual((code, f.running, len(out)), (0, False, 28), err)
        self.assertIn("got lost", err)

    def test_says_so_if_it_cannot_stop(self):
        f = FakeRadar(ignore_stop=True)
        code, _, err = self.go(f, "--seconds", "2")
        self.assertEqual(code, 2)
        self.assertIn("unplug", err)


class Esp32Format(unittest.TestCase):
    def test_examples_from_the_doc(self):
        p = {"id": 3, "x": 1.2, "y": 3.45, "vx": -0.1, "vy": -0.95}
        self.assertEqual(esp32.pack(1234, [p]).hex(), "a55a010cd20401037800" "5901f6ffa1ffa3")
        self.assertEqual(esp32.pack(1235, []).hex(), "a55a0103d30400d7")

    def test_radar_is_30_in_down_the_track(self):
        import run
        m = tracker.Mount(*run.RADAR_AT)
        # 2 m ahead of the radar and 0.5 m to its right: x along the road, y across it with left positive,
        # and the radar is 25 cm right of the center line
        self.assertAlmostEqual(m.point(0.5, 2.0)[0], 2.762)
        self.assertAlmostEqual(m.point(0.5, 2.0)[1], -0.75)
        self.assertAlmostEqual(m.point(-0.25, 1.0)[1], 0.0)      # 25 cm left of the radar is the center line
        x, y = m.vector(0.3, -1.0)                 # moving the radar must not change speeds
        self.assertAlmostEqual(x, -1.0)
        self.assertAlmostEqual(y, -0.3)

    def test_limits(self):
        far = [{"id": i, "x": 500.0, "y": -500.0, "vx": 0, "vy": 0, "range": 10 - i} for i in range(9)]
        b = esp32.pack(65536 + 7, far)
        self.assertEqual((struct.unpack_from("<H", b, 4)[0], b[6], b[7]), (7, 6, 8))
        self.assertEqual(struct.unpack_from("<2h", b, 8), (32767, -32768))


def free_port_pair():
    import socket
    while True:
        p = random.randint(20000, 40000)
        try:
            for q in (p, p + 1):
                s = socket.socket()
                s.bind(("127.0.0.1", q))
                s.close()
            return p
        except OSError:
            continue


@unittest.skipUnless(hasattr(os, "openpty"), "needs linux")
class Bridges(unittest.TestCase):
    def test_radar_unplugged_and_back(self):
        import tty
        with tempfile.TemporaryDirectory() as d:
            links, fake = [os.path.join(d, n) for n in ("cmd", "data")], FakeRadar()
            for real, link in zip(fake.ports, links):
                os.symlink(real, link)
            p = subprocess.Popen([sys.executable, os.path.join(HERE, "bridge_pi.py"), "--ports", *links,
                                  "--port", str(free_port_pair()), "--recordings", d],
                                 stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
            try:
                self.assertIn("waiting for the laptop", p.stdout.readline())
                for link in links:
                    os.remove(link)
                fake.close()
                for fd in (fake.cm, fake.dm, *fake.keep):      # pulls the cable out
                    os.close(fd)
                self.assertIn("unplugged", p.stdout.readline())
                self.assertIn("waiting for the radar", p.stdout.readline())
                back = FakeRadar()
                for real, link in zip(back.ports, links):
                    os.symlink(real, link)
                self.assertIn("waiting for the laptop", p.stdout.readline())
                p.terminate()
                self.assertEqual(p.wait(10), 0)
                back.close()
            finally:
                if p.poll() is None:
                    p.kill()
                p.stdout.close()

    def test_visualizer_through_the_bridge(self):
        # the fake radar plays the radar on the Pi, two sockets play TI's visualizer on the laptop
        import socket
        import tty
        f = FakeRadar()
        port = free_port_pair()
        esp, sl = os.openpty()             # plays the transmitter ESP32
        tty.setraw(sl)
        sent = []
        threading.Thread(target=lambda: [sent.append(os.read(esp, 4096)) for _ in iter(int, 1)], daemon=True).start()
        with tempfile.TemporaryDirectory() as d:
            pi = subprocess.Popen([sys.executable, os.path.join(HERE, "bridge_pi.py"), "--ports", *f.ports,
                                   "--port", str(port), "--recordings", d, "--send", os.ttyname(sl)],
                                  stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
            try:
                first = [pi.stdout.readline() for _ in range(2)]
                self.assertTrue(any("waiting for the laptop" in x for x in first), first)
                cli = socket.create_connection(("127.0.0.1", port), timeout=5)
                data = socket.create_connection(("127.0.0.1", port + 1), timeout=5)
                end = time.time() + 10
                while "resetDevice" not in f.lines and time.time() < end:
                    time.sleep(0.05)
                self.assertEqual([x for x in f.lines if x], ["resetDevice"])   # restarted before anything else
                # sent right away, like a quick click on Start: it has to wait for the restart, not get lost
                cli.sendall(b"sensorStart\n")
                got, end = b"", time.time() + 10
                while b"Done" not in got and time.time() < end:
                    got += cli.recv(1024)
                self.assertIn(b"sensorStart", got)
                self.assertEqual([x for x in f.lines if x], ["resetDevice", "sensorStart"])
                got, end = b"", time.time() + 5
                while got.count(radar.MAGIC) < 3 and time.time() < end:
                    got += data.recv(4096)
                self.assertGreaterEqual(got.count(radar.MAGIC), 3)
                end = time.time() + 5
                while b"".join(sent).count(b"\xA5\x5A\x01") < 3 and time.time() < end:
                    time.sleep(0.05)
                self.assertGreaterEqual(b"".join(sent).count(b"\xA5\x5A\x01"), 3)      # both at the same time
                # the visualizer closing has to stop the radar
                cli.close()
                data.close()
                end = time.time() + 8
                while f.running and time.time() < end:
                    time.sleep(0.05)
                self.assertFalse(f.running)
                self.assertEqual(f.lines[-1], "sensorStop")
                time.sleep(0.5)
                saved = [os.path.join(d, n) for n in os.listdir(d)]
                self.assertEqual(len(saved), 1)
                self.assertGreaterEqual(len(list(radar.replay(saved[0]))), 3)
                pi.terminate()
                self.assertEqual(pi.wait(10), 0)
            finally:
                if pi.poll() is None:
                    pi.kill()
                pi.stdout.close()
                f.close()


if __name__ == "__main__":
    unittest.main(verbosity=2)
