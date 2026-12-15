"""cvp-radar addition: replay one of our radar recordings (.bin) in TI's visualizer.

  pythonw cvp_replay.py                 asks for a recording, then opens the visualizer in replay mode
  python cvp_replay.py rec.bin [out]    only converts it to TI's replay file

Our recordings are the radar's raw bytes. TI's replay wants its own json, so every frame goes through
TI's own parser (parseStandardFrame), the same one the live view uses. Frames the Pi lost stay lost,
and the timing comes from the frame numbers, so it plays back at the real speed.
"""
import json
import os
import struct
import subprocess
import sys

sys.path.insert(1, '../common')
from parseFrame import parseStandardFrame
from demo_defines import DEMO_3D_PEOPLE_TRACKING

HERE = os.path.dirname(os.path.abspath(__file__))
# where the recordings are, the settings file they were made with, and where the converted files go.
# These defaults are next to this file; cvp_local.py (not in the repo) can point them somewhere else.
RECORDINGS = os.path.join(HERE, "recordings")
CFG = os.path.join(HERE, "people_pi.cfg")
OUT = os.path.join(HERE, "replays")
try:
    from cvp_local import RECORDINGS, CFG, OUT
except ImportError:
    pass
MAGIC = bytes([2, 1, 4, 3, 6, 5, 8, 7])
HEADER = struct.Struct('<Q8I')    # magic, version, total length, platform, frame number, cpu time, points, tlvs, subframe


def frames(data):
    """(frame number, bytes) for every whole frame. A frame with bytes missing is skipped: its length
    doesn't reach the next magic word."""
    i = data.find(MAGIC)
    while i >= 0 and i + HEADER.size <= len(data):
        _, _, length, _, num, _, _, _, _ = HEADER.unpack_from(data, i)
        end = i + length
        nxt = data.find(MAGIC, i + 8)
        if length >= HEADER.size and end <= len(data) and (nxt == end or (nxt < 0 and end == len(data))):
            yield num, data[i:end]
            i = nxt
        else:
            i = nxt


def period_ms(cfg_lines):
    for line in cfg_lines:
        w = line.split()
        if w and w[0] == "frameCfg" and len(w) > 5:
            return float(w[5])
    return 55.0


def plain(o):
    return o.tolist() if hasattr(o, "tolist") else str(o)


def convert(bin_path, out_path, cfg_path=CFG):
    with open(cfg_path) as f:
        cfg = [line for line in f.readlines() if line.strip()]
    step = period_ms(cfg)
    with open(bin_path, "rb") as f:
        data = f.read()
    out, first = [], None
    for num, frame in frames(data):
        try:
            d = parseStandardFrame(frame)
        except Exception:
            continue
        if d.get('error', 0) != 0:
            continue
        first = num if first is None else first
        out.append({'frameData': d, 'timestamp': int(round((num - first) * step))})
    with open(out_path, "w") as f:
        json.dump({'cfg': cfg, 'demo': DEMO_3D_PEOPLE_TRACKING, 'device': 'xWR6843', 'data': out}, f, default=plain)
    return len(out)


def cached_json(src):
    """The replay file for a recording, converted now unless it's already up to date. Raises if there's nothing to play."""
    if src.lower().endswith(".json"):
        return src
    os.makedirs(OUT, exist_ok=True)
    dst = os.path.join(OUT, os.path.splitext(os.path.basename(src))[0] + ".json")
    if not os.path.exists(dst) or os.path.getmtime(dst) < max(os.path.getmtime(src), os.path.getmtime(CFG)):
        if convert(src, dst) == 0:
            raise ValueError("no whole radar frames in " + src)
    return dst


def main():
    if len(sys.argv) > 1:
        src = sys.argv[1]
        dst = sys.argv[2] if len(sys.argv) > 2 else os.path.splitext(src)[0] + ".json"
        print("%d frames -> %s" % (convert(src, dst), dst))
        return
    import tkinter
    from tkinter import filedialog, messagebox
    root = tkinter.Tk()
    root.withdraw()
    src = filedialog.askopenfilename(title="Pick a radar recording to replay",
                                     initialdir=RECORDINGS if os.path.isdir(RECORDINGS) else HERE,
                                     filetypes=[("radar recordings", "*.bin"), ("already converted", "*.json")])
    if not src:
        return
    try:
        dst = cached_json(src)
    except Exception as e:
        messagebox.showerror("Radar replay", "Couldn't read the recording:\n%s" % e)
        return
    root.destroy()
    subprocess.Popen([sys.executable, "gui_main.py"], cwd=HERE, env=dict(os.environ, CVP_REPLAY=dst))


if __name__ == "__main__":
    main()
