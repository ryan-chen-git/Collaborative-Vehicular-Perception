# radar-pi

The radar side of the project. Runs on the Raspberry Pi: reads the TI IWR6843ISK over USB, gets the tracked people (position and velocity on the road), and sends them to the transmitter ESP32. It can also feed TI's visualizer on the laptop at the same time.

## Setup on the Pi (once)

```
sudo apt install python3-serial
sudo usermod -aG dialout $USER
```

Log out and back in after the second one. Copy this whole folder over, no other packages needed.

The radar runs TI's 3D people tracking firmware (`3D_people_track_6843_demo.bin` from TI's Radar Toolbox 4.30), which tracks people on the chip. To flash it, set the switches S1.1 to S1.5 to On Off On On Off, flash with TI's UniFlash, then set them back to Off Off On On Off.

Mounting: on the front face of the box, 30 in down the track from the start, 25 cm right of the road's center line, about 36.75 in up, facing down the track. Stand the board on its edge with the antennas at the top and the antenna side facing the road (`../docs/board_face.png`). Lying flat it looks at the ceiling and barely sees anyone. Stay at least 20 cm away while it runs.

## Running

Radar to the transmitter ESP32 (plugged into the Pi, `/dev/ttyACM0`):

```
python3 run.py --cfg people_pi.cfg --send --record recordings/x.bin
```

Radar to TI's visualizer on the laptop and to the transmitter at the same time:

```
python3 bridge_pi.py --send --send-log esp32_tx.log
```

The bridge passes the radar's command port on TCP 5000 and its data port on 5001. It restarts the radar when the laptop connects, stops it when the laptop goes away, picks the radar up again by itself if it gets unplugged, and saves every connection in `recordings/bridge_*.bin`. The laptop side is in `../visualizer`.

Without the radar:

```
python3 test.py                                                    # all the tests
python3 run.py --cfg people_pi.cfg --replay recordings/caution_1215.bin
```

Positions are in the road frame: x along the road from the start of the track, y across it from the center line, positive to the left. Where the radar sits in that frame is `RADAR_AT` at the top of `run.py` (`--at X Y HEADING` overrides it). What gets sent to the ESP32 is in `../communication/PI_LINK_FORMAT.md`.

## Settings files

- `people_pi.cfg` the one I use: TI's settings trimmed for the Pi 3 (stops looking past about 6.5 m, stricter detection so fewer ghost tracks, at most 6 people), so the frames are about half the size
- `people.cfg` TI's default settings for this board with our mounting, about 8 m range, up to 30 people
- `walk.cfg` only for TI's old out-of-box demo firmware, which gives raw points that `tracker.py` turns into people

`sensorPosition` in the people files is the radar's height in m, sideways turn and down tilt in degrees.

## Files

- `run.py` radar to people, printed, recorded and sent to the ESP32
- `bridge_pi.py` lets TI's visualizer on the laptop use the radar on the Pi, and sends to the ESP32 at the same time
- `radar.py` sends the settings, restarts and starts the radar, reads its frames (both firmwares)
- `esp32.py` the Pi to ESP32 messages
- `tracker.py` our own tracker for the old firmware
- `test.py` tests with a fake radar and a fake ESP32, no hardware needed
- `recordings/` raw radar data from the test runs, see its README

## Known problems

- The Pi 3's USB loses about 15 to 40% of the radar's frames. Tracking runs on the radar chip, so the lost frames only mean fewer updates (about 12 a second instead of 18).
- The radar pulls the Pi's 5 V below its limit while it runs, even on a 3 A supply. After a long dip the next start can give no data. Unplug the radar for 10 s to fix it. A powered USB hub for the radar would stop the dips.
- TI's firmware has to be restarted before every new set of settings. `run.py` and the bridge do that with `resetDevice`, but if it froze completely only unplugging helps.
- The Pi has no clock battery, so the times in the recording names jump back after it's been unplugged.
