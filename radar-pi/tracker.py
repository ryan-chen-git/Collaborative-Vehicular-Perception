"""Turns the radar's points into tracked people: position and velocity on the ground, in the taped road frame."""
import math

PERIOD = 0.1            # seconds per radar frame (frameCfg)
MIN_SPEED = 0.1         # m/s, below one speed step it isn't really moving
MIN_RANGE, MAX_RANGE = 0.4, 6.0
MAX_ANGLE = 60          # degrees to either side
LINK = 0.5              # points closer than this belong to the same body
GATE = 0.8              # how far a body can be from where i expected it, in meters
BORN_HITS, BORN_MISSES = 4, 2    # seen this many times to count as a person, missed more than this in a row = forget it
COAST = 0.3             # s without points before i say the person stopped instead of still moving
HOLD = 4.0              # s i remember a person who stopped, since the radar can't see people standing still
EDGE_HOLD = 1.0         # s if they were at the edge of the view, because they probably just left
POS_STD, SPEED_STD = 0.15, 0.3   # m and m/s, how noisy the radar's positions and speeds are
ACC_STD = 3.0           # m/s^2, how hard people change speed
GHOST_BACK, GHOST_ANGLE = 0.6, 25    # an echo shows up behind the real person, in about the same direction


class Mount:
    """Where the radar sits in the road frame. heading is where it points, in degrees counterclockwise from the road's +x."""

    def __init__(self, x=0.0, y=0.0, heading=90.0):
        self.x, self.y = x, y
        self.c, self.s = math.cos(math.radians(heading)), math.sin(math.radians(heading))

    def vector(self, right, ahead):
        return ahead * self.c + right * self.s, ahead * self.s - right * self.c

    def point(self, right, ahead):
        a, b = self.vector(right, ahead)
        return self.x + a, self.y + b


class Body:
    """A group of points that are close together. x is right, y is ahead."""

    def __init__(self, pts):
        w = sum(p[3] for p in pts)
        self.x = sum(p[0] * p[3] for p in pts) / w
        self.y = sum(p[1] * p[3] for p in pts) / w
        v = sum(p[2] * p[3] for p in pts) / w
        # legs and arms are slower than the rest of the body and drag the average down about 20%,
        # so i take the fastest part that's going the same way
        self.v = max((p[2] for p in pts if p[2] * v > 0), key=abs, default=v)
        self.snr = max(p[3] for p in pts)
        self.r, self.angle = math.hypot(self.x, self.y), math.degrees(math.atan2(self.x, self.y))


def bodies(points):
    """Moving points -> bodies."""
    flat = []
    for p in points:
        r = math.sqrt(p.x ** 2 + p.y ** 2 + p.z ** 2)
        if abs(p.v) < MIN_SPEED or not MIN_RANGE <= r <= MAX_RANGE:
            continue
        # distance and left/right are the parts the radar measures well, so i use those and skip the height.
        # this way tilting the board back doesn't move anyone either
        ahead = math.sqrt(max(0.0, r * r - p.x * p.x))
        if abs(math.degrees(math.atan2(p.x, ahead))) <= MAX_ANGLE:
            flat.append((p.x, ahead, p.v, max(p.snr, 1.0)))
    groups = []
    while flat:
        group, todo = [], [flat.pop()]
        while todo:
            a = todo.pop()
            group.append(a)
            near = [b for b in flat if math.hypot(a[0] - b[0], a[1] - b[1]) < LINK]
            flat = [b for b in flat if b not in near]
            todo += near
        groups.append(Body(group))
    return groups


class Person:
    def __init__(self, b):
        # i only know the speed along the line to the radar, so that's the starting guess
        self.s = [b.x, b.y, b.v * b.x / b.r, b.v * b.y / b.r]
        self.P = [[0.0] * 4 for _ in range(4)]
        for i, var in enumerate((POS_STD ** 2, POS_STD ** 2, 0.6 ** 2, 0.6 ** 2)):
            self.P[i][i] = var
        self.id = None
        self.hits, self.missed, self.ghost = 1, 0, 0
        self.snr = b.snr
        self.doppler = b.v

    @property
    def r(self):
        return math.hypot(self.s[0], self.s[1])

    @property
    def angle(self):
        return math.degrees(math.atan2(self.s[0], self.s[1]))

    def predict(self, dt):
        s, P = self.s, self.P
        s[0] += s[2] * dt
        s[1] += s[3] * dt
        for i in range(4):
            P[0][i] += dt * P[2][i]
            P[1][i] += dt * P[3][i]
        for i in range(4):
            P[i][0] += dt * P[i][2]
            P[i][1] += dt * P[i][3]
        q = ACC_STD ** 2
        for a in (0, 1):
            P[a][a] += q * dt ** 4 / 4
            P[a][a + 2] += q * dt ** 3 / 2
            P[a + 2][a] += q * dt ** 3 / 2
            P[a + 2][a + 2] += q * dt ** 2

    def _correct(self, h, z, var):
        # kalman update for one number z, where h says how it depends on (x, y, vx, vy)
        s, P = self.s, self.P
        Ph = [sum(P[a][b] * h[b] for b in range(4)) for a in range(4)]
        k = sum(h[a] * Ph[a] for a in range(4)) + var
        e = z - sum(h[a] * s[a] for a in range(4))
        for a in range(4):
            s[a] += Ph[a] / k * e
        for a in range(4):
            for b in range(4):
                P[a][b] -= Ph[a] * Ph[b] / k

    def update(self, b):
        self._correct([1, 0, 0, 0], b.x, POS_STD ** 2)
        self._correct([0, 1, 0, 0], b.y, POS_STD ** 2)
        # the radar only sees the part of the speed that's toward or away from it
        r = max(self.r, 0.2)
        self._correct([0, 0, self.s[0] / r, self.s[1] / r], b.v, SPEED_STD ** 2)
        self.hits += 1
        self.missed = 0
        self.snr = 0.7 * self.snr + 0.3 * b.snr
        self.doppler = b.v

    def stop(self):
        self.s[2] = self.s[3] = 0.0
        for a in (2, 3):
            for b in range(4):
                self.P[a][b] = self.P[b][a] = 0.0
            # they can shuffle around and start walking any way, so i'm unsure about both again
            self.P[a][a] = 0.6 ** 2
            self.P[a - 2][a - 2] = max(self.P[a - 2][a - 2], 0.3 ** 2)


class Tracker:
    def __init__(self, mount=None):
        self.mount = mount or Mount()
        self.people, self.maybe = [], []
        self.last = None
        self.next_id = 1

    def step(self, num, points):
        """One radar frame in, the list of people out."""
        if self.last is not None and num <= self.last:
            self.people, self.maybe, self.last = [], [], None    # the radar restarted, so old positions mean nothing
        gap = 1 if self.last is None else num - self.last
        self.last = num
        for t in self.people + self.maybe:
            if t.missed * PERIOD <= COAST or t.id is None:
                t.predict(gap * PERIOD)
        found = bodies(points)
        real = self._match(self.people, found, gap)
        left = [b for b in found if b not in real]
        # leftover bodies right next to a person are just their arms and legs
        left = [b for b in left if all(math.hypot(b.x - t.s[0], b.y - t.s[1]) > GATE for t in self.people)]
        used = self._match(self.maybe, left, gap, keep_going=True)
        self.maybe += [Person(b) for b in left if b not in used]
        for t in self.maybe:
            if t.missed == 0 and self._echo(t):
                t.ghost += 1
        self._births()
        self._stops_and_exits()
        return [self._out(t) for t in self.people]

    def _match(self, tracks, found, gap, keep_going=False):
        # random noise flips between toward and away, so someone i haven't confirmed yet has to keep going the same way
        pairs = sorted(((math.hypot(b.x - t.s[0], b.y - t.s[1]), i, j) for i, t in enumerate(tracks)
                        for j, b in enumerate(found)
                        if not keep_going or b.v * t.doppler > 0 or abs(b.v - t.doppler) < 0.5))
        done_t, done_b = set(), set()
        for d, i, j in pairs:
            if i not in done_t and j not in done_b and d <= GATE:
                done_t.add(i)
                done_b.add(j)
                tracks[i].update(found[j])
        for i, t in enumerate(tracks):
            if i not in done_t:
                t.missed += gap
        return [found[j] for j in done_b]

    def _echo(self, g):
        """Does this look like someone's reflection: behind them, same direction, moving the same way, and weaker?"""
        # the echo and the person show up together, so i can't wait for the person to be confirmed first
        return any(t.missed <= 3 and g.r > t.r + GHOST_BACK and abs(g.angle - t.angle) < GHOST_ANGLE
                   and g.doppler * t.doppler > 0 and g.snr <= t.snr for t in self.people + self.maybe)

    def _births(self):
        keep = []
        for t in self.maybe:
            if t.missed > BORN_MISSES:
                continue
            if t.hits >= BORN_HITS and t.ghost * 2 < t.hits:
                t.id = self.next_id
                self.next_id += 1
                self.people.append(t)
            else:
                keep.append(t)
        self.maybe = keep

    def _stops_and_exits(self):
        keep = []
        for t in self.people:
            out = t.missed * PERIOD
            if out > COAST:
                t.stop()
            edge = t.r > MAX_RANGE - 0.5 or abs(t.angle) > MAX_ANGLE - 8
            if out <= (EDGE_HOLD if edge else HOLD):
                keep.append(t)
        self.people = keep

    def _out(self, t):
        x, y = self.mount.point(t.s[0], t.s[1])
        vx, vy = self.mount.vector(t.s[2], t.s[3])
        return {"id": t.id, "x": x, "y": y, "vx": vx, "vy": vy, "speed": math.hypot(vx, vy), "range": t.r,
                "state": "moving" if t.missed * PERIOD <= COAST else "stopped", "age": t.missed * PERIOD}
