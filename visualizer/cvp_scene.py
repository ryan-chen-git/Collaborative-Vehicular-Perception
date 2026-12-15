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
RADAR_HEIGHT = 36.75 * IN   # 35.5 to 38 in up the box's front face, same as sensorPosition in people_pi.cfg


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
