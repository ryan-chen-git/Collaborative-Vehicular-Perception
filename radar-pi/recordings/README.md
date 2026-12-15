# recordings

Raw data from the radar (TI's frames, byte for byte, as they came over USB). Play one back without the radar:

```
python3 run.py --cfg people_pi.cfg --replay recordings/caution_1215.bin
```

The test runs from Dec 15 (TI people tracking firmware, `people_pi.cfg`, radar on the box at the track):

- `clear_drive_1215.bin` no people or obstructions, the robot drives the whole track. Nobody gets tracked.
- `caution_1215.bin` one person near the track the whole time, mostly slow, no crossing predicted
- `stop_predicted_1215.bin` a person walks across the road into the robot's path, the robot should stop before a collision
- `stand_on_road_1215.bin` a person on the road, the robot should stop completely
- `all_in_one_1215.bin` all of the above in one run

The Pi loses some frames on the way in (about 15 to 40%), so the frame numbers skip.

Used by `test.py` (TI's old out-of-box demo firmware, `walk.cfg`, from Nov 30):

- `walking_15s.bin` someone walking toward and away from the radar
- `nobody_moving_6s.bin` a quiet room
