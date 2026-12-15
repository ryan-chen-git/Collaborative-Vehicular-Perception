"""Runs the radar and prints the people it sees.

  python3 run.py                                        radar, until ctrl-c
  python3 run.py --seconds 15 --record walk.bin         radar for 15 s, and save the raw data
  python3 run.py --replay recordings/walking_15s.bin    no radar needed
  python3 run.py --at 1.5 0 90 --json                   radar is at (1.5, 0) in the road frame, facing +y
  python3 run.py --cfg people_pi.cfg --send             also sends the people to the ESP32 on the Pi's USB
  python3 run.py --cfg people.cfg                       TI people tracking firmware: prints the tracks it makes on the chip
"""
import argparse
import json
import math
import os
import signal
import sys

import esp32
import radar
import tracker

# where the radar is on the track: x, y in m from the start, and the way it faces in degrees.
# x runs down the track (along the road), y across it, positive to the left.
# the radar is 30 in past the start, faces down the track (0), and sits 25 cm right of the road's center line
# (12/14: set from how people standing on the center line read)
RADAR_AT = (30 * 0.0254, -0.25, 0.0)


def say(num, people, as_json, period):
    if as_json:
        keep = [{k: round(v, 3) if isinstance(v, float) else v for k, v in p.items()} for p in people]
        line = json.dumps({"t": round(num * period, 2), "people": keep})
    else:
        line = "%6.2f s  " % (num * period) + ("   ".join(
            "#%d (%+.2f, %+.2f) m  %.2f m/s %s" % (p["id"], p["x"], p["y"], p["speed"], p["state"])
            for p in people) or "-")
    print(line, flush=True)


def ti_people(frame, mount):
    """The people TI's firmware tracked on the chip, turned into the same dicts our tracker gives."""
    out = []
    for t in frame.tracks:
        x, y = mount.point(t.x, t.y)
        vx, vy = mount.vector(t.vx, t.vy)
        speed = math.hypot(vx, vy)
        lo, hi = frame.heights.get(t.id, (None, None))
        out.append({"id": t.id, "x": x, "y": y, "z": t.z, "vx": vx, "vy": vy, "speed": speed,
                    "range": math.hypot(t.x, t.y), "state": "moving" if speed > tracker.MIN_SPEED else "stopped",
                    "height": hi, "points": frame.owners.count(t.id), "conf": t.conf})
    return out


def step(people, frame, mount):
    # the people tracking firmware already tracked everyone, the old demo only gives points so we track them here
    return ti_people(frame, mount) if getattr(frame, "ti", False) else people.step(frame[0], frame[1])


def quit_nicely(*_):
    raise KeyboardInterrupt


def main():
    a = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    a.add_argument("--cfg", default=os.path.join(os.path.dirname(os.path.abspath(__file__)), "walk.cfg"))
    a.add_argument("--seconds", type=float, default=0, help="the radar stops by itself after this long")
    a.add_argument("--replay", help="use a recorded file instead of the radar")
    a.add_argument("--record", help="save the raw radar data to this file")
    a.add_argument("--at", nargs=3, type=float, default=RADAR_AT, metavar=("X", "Y", "HEADING"))
    a.add_argument("--ports", nargs=2, metavar=("COMMAND", "DATA"), help="if it can't find them by itself")
    a.add_argument("--json", action="store_true", help="one json object per frame, for another program to read")
    a.add_argument("--send", nargs="?", const="/dev/ttyACM0", metavar="PORT", help="send the people to the transmitter ESP32 on this port")
    a.add_argument("--send-log", help="save what the ESP32 prints to this file")
    o = a.parse_args()
    mount = tracker.Mount(*o.at)
    people = tracker.Tracker(mount)
    period = radar.frame_period(o.cfg)
    out = esp32.Sender(o.send, open(o.send_log, "wb") if o.send_log else None) if o.send else None

    if o.replay:
        for frame in radar.replay(o.replay):
            say(frame[0], step(people, frame, mount), o.json, period)
        return 0

    # kill and closing the terminal should stop the radar too, not just ctrl-c
    for s in (signal.SIGTERM, getattr(signal, "SIGHUP", None)):
        if s:
            signal.signal(s, quit_nicely)
    r, rec, code = None, None, 0
    last, seen = int(round(o.seconds / period)), 0
    try:
        cfg = radar.read_cfg(o.cfg, o.seconds)
        rec = open(o.record, "wb") if o.record else None
        r = radar.Radar(*(o.ports or ()))
        r.start(cfg)
        print("radar started, ctrl-c to stop", file=sys.stderr)
        for frame in r.frames(rec):
            seen = frame[0]
            now = step(people, frame, mount)
            if out:
                out.send(frame[0], now)        # every frame, even with nobody, so the robot knows the link is alive
            say(frame[0], now, o.json, period)
            if last and frame[0] >= last:
                break
    except KeyboardInterrupt:
        pass
    except radar.RadarError as e:
        # the radar sends exactly `last` frames, so if the very last ones got lost there is nothing left to wait for
        if last and seen and seen >= last - 5:
            print("the last %d frame(s) got lost, done anyway" % (last - seen), file=sys.stderr)
        else:
            print("stopped: %s" % e, file=sys.stderr)
            code = 1
    except Exception as e:
        print("stopped: %s" % e, file=sys.stderr)
        code = 1
    finally:
        # a second ctrl-c in here shouldn't leave the radar running
        for s in (signal.SIGINT, signal.SIGTERM, getattr(signal, "SIGHUP", None)):
            if s:
                signal.signal(s, signal.SIG_IGN)
        if r:
            if r.close():
                print("radar stopped", file=sys.stderr)
            else:
                print("couldn't confirm that the radar stopped, so unplug it", file=sys.stderr)
                code = 2
        if rec:
            rec.close()
    return code


if __name__ == "__main__":
    sys.exit(main())
