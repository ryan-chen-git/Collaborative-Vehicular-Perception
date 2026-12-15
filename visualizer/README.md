# visualizer

TI's Industrial Visualizer, running on the laptop, showing the radar that's plugged into the Pi. TI's app only takes COM port numbers, so I run it from TI's Python source with a few changes:

- it also accepts network addresses (`socket://host:port`), so it can reach `../radar-pi/bridge_pi.py` on the Pi over Wi-Fi
- it draws our track and the radar's box in the 3D plot (`cvp_scene.py`, all the measurements are at the top)
- it draws each tracked person as a box standing on the floor instead of one floating around their chest
- it shows the radar at its real height even before a settings file is loaded

TI's code isn't in this repo, only our changes: `ti_visualizer.patch` for the four TI files, and `cvp_scene.py`.

## Setup (once, Windows)

1. Get TI's Radar Toolbox 4.30 and unzip `tools/visualizers/Applications_Visualizer` from it.
2. Copy `cvp_scene.py` into its `common` folder.
3. Apply the patch from inside `Applications_Visualizer` (Git Bash): `patch -p1 < path/to/ti_visualizer.patch`
4. Make a Python 3.10 environment and install `requirements.txt`. TI's own list needs numpy 1.19, which doesn't exist for Python 3.10, so these are the versions I use:

```
py -3.10 -m venv venv
venv\Scripts\python -m pip install -r requirements.txt
```

## Running

On the Pi: `python3 bridge_pi.py --send` (see `../radar-pi`). The laptop's hotspot has to be on, and the Pi on it (it's at 192.168.137.62).

On the laptop, from `Applications_Visualizer\Industrial_Visualizer` (it finds `../common` from there), with the environment's Python:

```
path\to\venv\Scripts\python gui_main.py
```

Then in the window:

- CLI COM `socket://192.168.137.62:5000`, DATA COM `socket://192.168.137.62:5001`
- Device xWR6843, Demo 3D People Tracking, Connect, wait about 3 s while the Pi restarts the radar
- Select Configuration `../radar-pi/people_pi.cfg`, then Start and Send Configuration, once. A second Start without reconnecting freezes TI's firmware.

Closing the window (or Reset Connection) makes the Pi stop the radar. Each connection is saved on the Pi in `recordings/bridge_*.bin`.

The 3D plot is in the radar's frame (x to its right, y ahead of it, z up from the floor). What goes to the robot is in the road frame instead, see `../communication/PI_LINK_FORMAT.md`.
