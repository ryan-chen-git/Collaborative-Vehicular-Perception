"""Show and check what the receiver ESP32 gets. Usage: python3 read_receiver.py PORT

Checks the transmitter's four simulated people, IDs 1 to 4 (CVP_TX_SOURCE=SIM):
    x = 100 * id, y = frame mod 200 - 100, vx = 0, vy = 10   (cm and cm/s)
Needs pyserial: python3 -m pip install pyserial
"""
import re
import sys

import serial


def expected(frame):
    y = frame % 200 - 100
    return ";".join(f"{person}:{100 * person}:{y}:0:10" for person in (1, 2, 3, 4))


def main():
    if len(sys.argv) != 2:
        sys.exit("Usage: python3 read_receiver.py PORT   "
                 "(list ports: python3 -m serial.tools.list_ports)")
    port = serial.Serial()
    port.port, port.baudrate, port.timeout = sys.argv[1], 115200, 0.5
    port.dtr = port.rts = False
    port.open()
    print("Listening. Ctrl+C to stop.", flush=True)

    correct = wrong = rejected = missed = 0
    last = None
    try:
        while True:
            line = port.readline().decode(errors="replace").strip()
            if "result=REJECT" in line:
                rejected += 1
                print("REJECTED ", line, flush=True)
                continue
            if "BOOT" in line or "_READY" in line or "ROBOT_LINK" in line:
                print(line, flush=True)
            found = re.search(r"event=TRAJ .*frame=(\d+) count=\d+ people=(\S+)", line)
            if not found:
                continue
            frame, people = int(found[1]), found[2]
            if last is not None and last < frame:
                missed += frame - last - 1
            last = frame
            if people == expected(frame):
                correct += 1
                if correct == 1 or frame % 10 == 0:  # once a second
                    ids = ", ".join(p.split(":")[0] for p in people.split(";"))
                    print(f"CORRECT  frame {frame}: people {ids} at y={frame % 200 - 100}   "
                          f"[correct {correct}, wrong {wrong}, rejected {rejected}, "
                          f"missed {missed}]", flush=True)
            else:
                wrong += 1
                print(f"WRONG    frame {frame}: got {people}, expected {expected(frame)}",
                      flush=True)
    except KeyboardInterrupt:
        pass
    print(f"\nTotal: correct {correct}, wrong {wrong}, rejected {rejected}, missed {missed}")


if __name__ == "__main__":
    main()
