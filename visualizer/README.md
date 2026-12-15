# visualizer

TI's Industrial Visualizer, running on the laptop, for the radar that's plugged into the Pi, and for replaying our recordings. TI's app only takes COM port numbers, so I run it from TI's Python source with these changes:

- it also accepts network addresses (`socket://host:port`), so it can reach `../radar-pi/bridge_pi.py` on the Pi over Wi-Fi, and fills in the Pi's addresses when no radar is plugged into the laptop
- it draws our track and the radar's box in the 3D plot
- it draws each tracked person as a box standing on the floor instead of one floating around their chest, and shows the radar at its real height
- it draws each person's predicted path the way the 3pi+ predicts it (see below), live and in replays
- **Playback > Open Recording...** replays one of our `.bin` recordings, with TI's play/pause button and timeline slider. TI's own replay crashed on its saved data (it loads lists where the plots expect arrays), on Cancel, and on pressing Replay after the end; those are fixed too

TI's code isn't in this repo, only our changes: `ti_visualizer.patch` for five TI files, plus `cvp_scene.py` (drawing, track measurements and the robot's prediction constants at the top) and `cvp_replay.py` (turns a recording into TI's replay format).

## Setup (once, Windows)

1. Get TI's Radar Toolbox 4.30 and unzip `tools/visualizers/Applications_Visualizer` from it.
2. Copy `cvp_scene.py` into its `common` folder and `cvp_replay.py` into its `Industrial_Visualizer` folder.
3. Apply the patch from inside `Applications_Visualizer` (Git Bash): `patch -p1 < path/to/ti_visualizer.patch`
4. Make a Python 3.10 environment and install `requirements.txt`. TI's own list needs numpy 1.19, which doesn't exist for Python 3.10, so these are the versions I use:

```
py -3.10 -m venv venv
venv\Scripts\python -m pip install -r requirements.txt
```

5. For replays, `cvp_replay.py` looks next to itself for a `recordings` folder, `people_pi.cfg` (copy it from `../radar-pi`) and a `replays` folder for the converted files. To keep them somewhere else, put a `cvp_local.py` next to it with `RECORDINGS = r"..."`, `CFG = r"..."` and `OUT = r"..."`.

## Running live

On the Pi: `python3 bridge_pi.py --send` (see `../radar-pi`). The laptop's hotspot has to be on, and the Pi on it (it's at 192.168.137.62).

On the laptop, from `Applications_Visualizer\Industrial_Visualizer` (it finds `../common` from there), with the environment's Python:

```
path\to\venv\Scripts\pythonw gui_main.py
```

Then in the window:

- CLI COM `socket://192.168.137.62:5000`, DATA COM `socket://192.168.137.62:5001` (filled in already when no radar is on the laptop's USB)
- Device xWR6843, Demo 3D People Tracking, Connect, wait about 3 s while the Pi restarts the radar
- Select Configuration `../radar-pi/people_pi.cfg`, then Start and Send Configuration, once. A second Start without reconnecting freezes TI's firmware.

Closing the window (or Reset Connection) makes the Pi stop the radar. Each connection is saved on the Pi in `recordings/bridge_*.bin`.

## Replaying a recording

Playback > Open Recording..., pick a `.bin` (or an already converted `.json`), then Replay. It converts the recording the first time (every frame goes through TI's own parser, the same one the live view uses) and keeps the result. It plays at the real speed, frames the Pi lost stay lost, the slider jumps around, and Open Recording again switches to another one.

## Predicted paths

The same prediction as `TrajectoryTest/TrajectoryCARModule.lf` on the 3pi+: each person keeps their current velocity for the next 3 s (`COLLISION_HORIZON`), and the robot's path is the line plus or minus 10 cm (`Y_BUFFER`, the red dashed lines on the road).

- red, with a cross where they step in: the person is in the robot's path within 3 s. The robot stops if it reaches that spot then.
- orange: heading for the line. The robot slows down for them when they're within 1 m ahead of it.
- grey: moving away from the line
- ticks at 1, 2 and 3 s

The recordings don't have the car in them, so a replay can't show whether the robot actually stopped, only what it was predicting about the people.

The 3D plot is in the radar's frame (x to its right, y ahead of it, z up from the floor). What goes to the robot is in the road frame instead, see `../communication/PI_LINK_FORMAT.md`.
