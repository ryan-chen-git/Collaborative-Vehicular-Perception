"""Pedestrian trajectory baseline for the Pi."""
import argparse
import json
import math
import sys
from dataclasses import dataclass


def number(value):
    if type(value) not in (int, float) or not math.isfinite(value):
        raise ValueError("expected a finite number")
    return value


def integer(value, maximum):
    if type(value) is not int or not 0 <= value <= maximum:
        raise ValueError(f"expected an integer from 0 to {maximum}")
    return value


@dataclass(frozen=True)
class FloorFrame:
    # Measured floor coordinates of the radar origin and yaw of its first
    # horizontal axis. Field calibration is pending. Inputs must be planar.
    x: float
    y: float
    yaw_deg: float

    def rotate(self, x, y):
        angle = math.radians(number(self.yaw_deg))
        c, s = math.cos(angle), math.sin(angle)
        return c*x - s*y, s*x + c*y

    def position(self, x, y):
        dx, dy = self.rotate(x, y)
        return number(self.x) + dx, number(self.y) + dy


@dataclass(frozen=True)
class Track:
    ms: int
    x: float
    y: float
    vx: float
    vy: float

    def at(self, seconds):
        return (self.x + seconds*self.vx, self.y + seconds*self.vy)


class Predictor:
    def __init__(self, frame, timeout_ms=300):
        self.frame = frame
        # Provisional timeout from TrajectoryTest.lf; measure on actual hardware.
        self.timeout_ms = integer(timeout_ms, 2**32-1)
        self.tracks = {}
        self.last_time = -1

    def handle(self, event):
        """Process an observation or timer tick on one monotonic Pi timebase."""
        now = integer(event["now_ms"], 2**63-1)
        if now < self.last_time:
            raise ValueError("now_ms went backward")
        status = "tick"
        if event["type"] == "observation":
            pid = integer(event["pedestrian_id"], 255)
            ms = integer(event["observed_ms"], now)
            x, y = self.frame.position(number(event["x"]), number(event["y"]))
            vx, vy = self.frame.rotate(number(event["vx"]), number(event["vy"]))
            if max(abs(x), abs(y)) > 1000 or max(abs(vx), abs(vy)) > 20:
                raise ValueError("observation outside communication packet bounds")
            if now-ms > self.timeout_ms:
                status = "stale_observation"
            elif pid in self.tracks and ms <= self.tracks[pid].ms:
                status = "duplicate_or_late"
            else:
                self.tracks[pid] = Track(ms, x, y, vx, vy)
                status = "updated"
        elif event["type"] != "tick":
            raise ValueError("unknown event type")

        self.last_time = now
        active, expired = [], []
        for pid, track in sorted(self.tracks.items()):
            age = now - track.ms
            if age > self.timeout_ms:
                expired.append(pid)
                continue
            x, y = track.at(age / 1000)
            if max(abs(x), abs(y)) > 1000:
                expired.append(pid)
                continue
            # Mirrors CvpPedestrianData. Encode this snapshot once at handoff.
            state = dict(position=dict(x=x, y=y), velocity=dict(x=track.vx, y=track.vy),
                         acceleration=dict(x=0.0, y=0.0))
            path = []
            for dt in (0, 1, 2, 3):
                px, py = track.at(age / 1000 + dt)
                path.append(dict(dt_s=dt, x=px, y=py))
            active.append(dict(pedestrian_id=pid, observed_ms=track.ms,
                               age_ms=age, pedestrian=state, forecast=path))
        for pid in expired:
            del self.tracks[pid]
        return dict(now_ms=now, status=status, tracks=active, expired_ids=expired)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("events", nargs="?", type=argparse.FileType("r"), default=sys.stdin)
    group = parser.add_mutually_exclusive_group(required=True)
    group.add_argument("--track-frame", action="store_true", help="inputs already in track axes")
    group.add_argument("--radar-pose", type=float, nargs=3, metavar=("X", "Y", "YAW_DEG"))
    parser.add_argument("--timeout-ms", type=int, default=300)
    args = parser.parse_args()
    predictor = Predictor(FloorFrame(*(args.radar_pose or (0, 0, 0))), args.timeout_ms)
    for line_no, line in enumerate(args.events, 1):
        if line.strip():
            try:
                print(json.dumps(predictor.handle(json.loads(line)), allow_nan=False), flush=True)
            except (KeyError, TypeError, ValueError, OverflowError) as err:
                parser.exit(2, f"Invalid event on line {line_no}: {err}\n")


if __name__ == "__main__":
    main()
