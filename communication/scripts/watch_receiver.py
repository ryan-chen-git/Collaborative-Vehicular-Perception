"""Live view of the packets the receiver ESP32 accepts. Usage: python3 watch_receiver.py PORT

Works with any data source (radar, fake or simulated). Needs pyserial.
"""
import re
import sys
import time
from collections import deque

import serial

STALE_S = 0.5  # same limit the car uses


def main():
    if len(sys.argv) != 2:
        sys.exit("Usage: python3 watch_receiver.py PORT   "
                 "(list ports: python3 -m serial.tools.list_ports)")
    port = serial.Serial()
    port.port, port.baudrate, port.timeout = sys.argv[1], 115200, 0.1
    port.dtr = port.rts = False

    accepted = rejected = missed = 0
    session = last_seq = last_time = None
    reason = ""
    people = []
    times, recent = deque(), deque(maxlen=12)
    buf, drawn = b"", 0.0
    try:
        while True:
            try:
                if not port.is_open:
                    port.open()
                buf += port.read(max(1, port.in_waiting))
                problem = ""
            except (serial.SerialException, OSError):  # unplugged, or in use elsewhere
                port.close()
                problem = f"CAN'T READ {sys.argv[1]}: unplugged or open in another program. Retrying"
                time.sleep(0.5)
            *lines, buf = buf.split(b"\n")
            now = time.time()
            for raw in lines:
                line = raw.decode(errors="replace").strip()
                if "event=AUTH" in line and "result=REJECT" in line:
                    rejected += 1
                    found = re.search(r"reason=(\S+)", line)
                    reason = found[1] if found else "unknown"
                    recent.append(f"{time.strftime('%H:%M:%S')}  REJECTED {reason}")
                found = re.search(r"event=TRAJ sess=(\d+) seq=(\d+) .*frame=(\d+) "
                                  r"count=(\d+) people=(\S+)", line)
                if not found:
                    continue
                sess, seq, frame, _ = (int(v) for v in found.groups()[:4])
                if sess == session and seq > last_seq:
                    missed += seq - last_seq - 1
                session, last_seq, last_time = sess, seq, now
                accepted += 1
                times.append(now)
                people = ([] if found[5] == "none" else
                          [[int(v) for v in p.split(":")] for p in found[5].split(";")])
                summary = "  ".join(f"#{p[0]}({p[1] / 100:.2f}, {p[2] / 100:.2f})" for p in people)
                recent.append(f"{time.strftime('%H:%M:%S')}  frame {frame:<6}{summary or 'nobody'}")

            if now - drawn < 0.1:
                continue
            drawn = now
            while times and now - times[0] > 2:
                times.popleft()
            if problem:
                state = problem
            elif last_time is None:
                state = "WAITING for the first packet"
            elif now - last_time > STALE_S:
                state = f"NO DATA for {now - last_time:.1f} s"
            else:
                state = f"RECEIVING, {len(times) / 2:.0f} packets/s"
            out = [f"{state}", f"accepted {accepted}   rejected {rejected}"
                   f"{f' (last: {reason})' if reason else ''}   lost over radio {missed}", "",
                   f"People now: {len(people)}", "   ID   x (m)   y (m)   speed (m/s)"]
            out += [f"  {p[0]:>3}  {p[1] / 100:6.2f}  {p[2] / 100:6.2f}   "
                    f"{(p[3] ** 2 + p[4] ** 2) ** 0.5 / 100:6.2f}" for p in people]
            out += [""] * (6 - len(people)) + ["", "Latest packets: #ID(x, y)"]
            out += list(recent) + ["", "Ctrl+C to stop"]
            # Redraw in place; no wrapping, so long packets are cut at the window edge.
            sys.stdout.write("\x1b[?7l\x1b[H" + "".join(l + "\x1b[K\n" for l in out) + "\x1b[J")
            sys.stdout.flush()
    except KeyboardInterrupt:
        pass
    finally:
        sys.stdout.write("\x1b[?7h\n")


if __name__ == "__main__":
    print("\x1b[2J", end="")
    main()
