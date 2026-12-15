# cvp-radar addition: draws our track and the radar's box in TI's 3D plot.
# The plot is in the radar's frame: x to the radar's right, y straight ahead of it, z up from the floor.
# All sizes are the ones we measured, in inches.
import numpy as np
import pyqtgraph.opengl as gl

from graph_utilities import getBoxLines

IN = 0.0254

ROAD_LENGTH = 150 * IN
ROAD_WIDTH = 5 * IN
RADAR_X = 30 * IN          # the box's front face (and the radar) is this far down the road from its start
RADAR_RIGHT = 0.25         # m from the road's center line to the radar, same as RADAR_AT in cvp-radar/run.py
BOX_SIDE = 15.5 * IN
BOX_HEIGHT = 40 * IN
# filled into CLI COM / DATA COM when no radar is plugged into this laptop: bridge_pi.py on the Pi
PI_CLI = "socket://192.168.137.62:5000"
PI_DATA = "socket://192.168.137.62:5001"
RADAR_HEIGHT = 36.75 * IN   # 35.5 to 38 in up the box's front face, same as sensorPosition in people_pi.cfg

# the 3pi+'s prediction, copied from TrajectoryTest/TrajectoryCARModule.lf so the plot shows what it decides on
Y_BUFFER = 0.1008          # m either side of the line: inside it the person is in the robot's path
COLLISION_HORIZON = 3.0    # s it looks ahead, people keep their current velocity
CAUTION_DISTANCE = 1.0     # m ahead of the robot where people moving toward the line slow it down


def _road(along, across):
    """Road coordinates (along from the start, across with left positive) to the plot's (x, y)."""
    return -RADAR_RIGHT - across, along - RADAR_X


def _line(points, color, width=2):
    return gl.GLLinePlotItem(pos=np.array(points, dtype=float), color=color, width=width, antialias=True, mode="lines")


def add(view):
    z = 0.003              # a hair above the grid so they don't flicker
    half = ROAD_WIDTH / 2

    # road surface
    a, b, c, d = (_road(0, half), _road(ROAD_LENGTH, half), _road(ROAD_LENGTH, -half), _road(0, -half))
    verts = np.array([[[*a, z], [*b, z], [*c, z]], [[*a, z], [*c, z], [*d, z]]])
    surface = gl.GLMeshItem(vertexes=verts, smooth=False, drawEdges=False, color=(0.55, 0.55, 0.6, 0.45))
    surface.setGLOptions("translucent")
    view.addItem(surface)

    # edges, start line (green) and end line (red)
    edges = []
    for s in (half, -half):
        edges += [(*_road(0, s), z), (*_road(ROAD_LENGTH, s), z)]
    view.addItem(_line(edges, (1, 1, 1, 0.9)))
    view.addItem(_line([(*_road(0, half), z), (*_road(0, -half), z)], (0.2, 1, 0.3, 1), 4))
    view.addItem(_line([(*_road(ROAD_LENGTH, half), z), (*_road(ROAD_LENGTH, -half), z)], (1, 0.3, 0.3, 1), 4))

    # dashed center line, 10 cm dashes
    dashes, s = [], 0.0
    while s < ROAD_LENGTH:
        dashes += [(*_road(s, 0), z), (*_road(min(s + 0.1, ROAD_LENGTH), 0), z)]
        s += 0.2
    view.addItem(_line(dashes, (1, 0.85, 0.2, 1)))

    # the box the radar sits on: front face at the radar (y = 0), centered on it
    box = getBoxLines(-BOX_SIDE / 2, -BOX_SIDE, 0, BOX_SIDE / 2, 0, BOX_HEIGHT)
    view.addItem(_line(box, (1, 0.6, 0.1, 1)))

    # the robot's path: people predicted inside these two red lines within 3 s make it stop
    lane, s = [], 0.0
    while s < ROAD_LENGTH:
        for side in (Y_BUFFER, -Y_BUFFER):
            lane += [(*_road(s, side), z), (*_road(min(s + 0.05, ROAD_LENGTH), side), z)]
        s += 0.15
    view.addItem(_line(lane, (1, 0.25, 0.25, 0.8)))


RED, ORANGE, GREY = (1, 0.2, 0.2, 1), (1, 0.6, 0.1, 1), (0.85, 0.85, 0.85, 0.9)
_paths = []


def predict(along, across, v_along, v_across):
    """The robot's view of one person: where they'll be over the next 3 s, and if they get into its path.
    Returns (points every 0.1 s, color, seconds until they're within Y_BUFFER of the line or None)."""
    steps = [i * 0.1 for i in range(int(COLLISION_HORIZON / 0.1) + 1)]
    points = [(along + v_along * t, across + v_across * t) for t in steps]
    if abs(across) <= Y_BUFFER:
        enter = 0.0
    elif v_across != 0 and (across > 0) != (v_across > 0):
        enter = (abs(across) - Y_BUFFER) / abs(v_across)      # moving toward the line
        enter = enter if enter <= COLLISION_HORIZON else None
    else:
        enter = None
    if enter is not None:
        color = RED
    elif (across < 0 and v_across > 0) or (across > 0 and v_across < 0):
        color = ORANGE           # heading for the line, the robot slows down when they're within 1 m ahead of it
    else:
        color = GREY
    return points, color, enter


def show_predictions(view, tracks, count):
    """Draws every tracked person's predicted path on the floor, the way the 3pi+ works it out.
    tracks is TI's track array in the plot's frame: [id, x, y, z, vx, vy, ...]."""
    n = 0 if tracks is None else int(count)
    while len(_paths) < n:
        item = gl.GLLinePlotItem(pos=np.zeros((2, 3)), width=3, antialias=True, mode="lines")
        view.addItem(item)
        _paths.append(item)
    z = 0.03
    for i, item in enumerate(_paths):
        if i >= n:
            item.setVisible(False)
            continue
        x, y, vx, vy = tracks[i, 1], tracks[i, 2], tracks[i, 4], tracks[i, 5]
        along, across = y + RADAR_X, -RADAR_RIGHT - x        # plot frame to road frame
        points, color, enter = predict(along, across, vy, -vx)
        segs = []
        for (a1, c1), (a2, c2) in zip(points, points[1:]):
            segs += [(*_road(a1, c1), z), (*_road(a2, c2), z)]
        for k in (10, 20, 30):          # ticks at 1, 2 and 3 s
            a, c = points[k]
            segs += [(*_road(a - 0.03, c), z), (*_road(a + 0.03, c), z)]
        if enter is not None:           # a cross where they step into the robot's path
            a, c = along + vy * enter, across - vx * enter
            segs += [(*_road(a - 0.06, c - 0.06), z), (*_road(a + 0.06, c + 0.06), z),
                     (*_road(a - 0.06, c + 0.06), z), (*_road(a + 0.06, c - 0.06), z)]
        item.setData(pos=np.array(segs, dtype=float), color=color)
        item.setVisible(True)
