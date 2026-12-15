"""Lets TI's visualizer on the laptop use the radar that's plugged into the Pi, over the hotspot.

  python3 bridge_pi.py          on the Pi (radar plugged in)
  python3 bridge_pi.py --send   also sends the tracked people to the transmitter ESP32 at the same time

then in the visualizer (run from TI's source, see README) use CLI COM  socket://192.168.137.62:5000
and DATA COM  socket://192.168.137.62:5001. Port 5000 carries the radar's command port and 5001 its data port, byte for byte. When the laptop
connects i restart the radar first (TI's people firmware has to be restarted before every new config),
and when the laptop goes away i stop the radar, so closing the visualizer can't leave it running.
Everything the radar sends is also saved in recordings/ so it can go on the replay page.
"""
import argparse
import os
import queue
import signal
import socket
import sys
import threading
import time

import esp32
import radar
import run
import tracker

HERE = os.path.dirname(os.path.abspath(__file__))


def log(msg):
    print(time.strftime("%H:%M:%S ") + msg, flush=True)


def keepalive(s):
    # notice a dropped Wi-Fi link in about 10 s instead of hours, so the radar gets stopped
    s.setsockopt(socket.SOL_SOCKET, socket.SO_KEEPALIVE, 1)
    for name, val in (("TCP_KEEPIDLE", 4), ("TCP_KEEPINTVL", 2), ("TCP_KEEPCNT", 3)):
        if hasattr(socket, name):
            s.setsockopt(socket.IPPROTO_TCP, getattr(socket, name), val)
    s.settimeout(5)


class Bridge:
    def __init__(self, r, rec_dir):
        self.r = r
        self.rec_dir = rec_dir
        self.lock = threading.Lock()       # one writer at a time on the command port
        self.busy = threading.Lock()       # one reset or stop at a time, an old session's stop can overlap a new session's reset
        self.cli = self.data = None        # the laptop's sockets, when it's connected
        self.rec = None
        self.resetting = False
        self.reply = ""
        self.frames = 0
        self.out = queue.Queue()
        self.sender, self.raw = None, queue.Queue()
        self.lost = threading.Event()      # set when the radar's usb goes away
        self.session = 0                   # counts laptop connections, so an old one can't stop a newer one's radar

    # the two radar ports are read all the time, so nothing piles up while nobody is connected
    def read_port(self, port):
        try:
            return port.read(port.in_waiting or 1)
        except OSError:
            self.lost.set()
            time.sleep(1)
            return b""

    def read_cli(self):
        while True:
            b = self.read_port(self.r.cmd)
            if not b:
                continue
            if self.resetting:
                self.reply += b.decode("ascii", "replace")
            elif self.cli:
                try:
                    self.cli.sendall(b)
                except OSError:
                    pass                   # the cli thread notices and cleans up

    def read_data(self):
        # this thread only reads and saves, the Wi-Fi side gets its own thread so a slow link can't make me miss radar bytes
        tail = b""
        while True:
            b = self.read_port(self.r.data)
            if not b:
                continue
            self.frames += (tail + b).count(radar.MAGIC)
            tail = (tail + b)[-(len(radar.MAGIC) - 1):]       # a magic word can be split between two reads
            if self.rec:
                self.rec.write(b)
            if self.data:
                self.out.put(b)
            if self.sender:
                self.raw.put(b)

    def send_people(self, mount):
        """Same radar bytes as the visualizer gets, turned into people for the ESP32."""
        parser, people = radar.FrameParser(), tracker.Tracker(mount)
        while True:
            for frame in parser.feed(self.raw.get()):
                self.sender.send(frame[0], run.step(people, frame, mount))

    def send_data(self):
        while True:
            b = self.out.get()
            conn = self.data
            if conn:
                try:
                    conn.sendall(b)
                except OSError:
                    if self.data is conn:
                        self.data = None

    def write(self, b):
        with self.lock:
            try:
                self.r.cmd.write(b)
            except OSError:
                self.lost.set()

    def reset(self):
        """resetDevice, and wait until the radar has rebooted and shows its prompt again."""
        with self.busy:
            return self._reset()

    def _reset(self):
        self.reply, self.resetting = "", True
        try:
            self.write(b"resetDevice\n")
            time.sleep(1.5)                # the old firmware can still answer for a moment before it reboots
            end = time.monotonic() + 8
            while time.monotonic() < end:
                self.reply = ""
                self.write(b"\n")
                time.sleep(0.5)
                if self.reply.rstrip().endswith(radar.Radar.PROMPT):
                    return True
            return False
        finally:
            self.resetting = False

    def stop(self, why):
        with self.busy:
            return self._stop(why)

    def _stop(self, why):
        self.reply, self.resetting = "", True
        try:
            for _ in range(3):
                self.write(b"sensorStop\n")
                time.sleep(0.5)
                if "Done" in self.reply:
                    log("radar stopped (%s)" % why)
                    return True
            log("couldn't confirm that the radar stopped (%s), unplug it" % why)
            return False
        finally:
            self.resetting = False

    def serve_cli(self, conn):
        keepalive(conn)
        self.session += 1
        mine = self.session
        log("laptop connected, restarting the radar")
        if not self.reset():
            log("the radar didn't come back after resetDevice, unplug it and plug it back in")
        self.cli = conn
        try:
            while True:
                try:
                    b = conn.recv(4096)
                except socket.timeout:
                    continue
                if not b:
                    break
                self.write(b)
        except OSError:
            pass
        finally:
            conn.close()
            if self.session == mine:       # a newer connection has its own radar now, leave it alone
                self.cli = None
                self.stop("laptop went away")

    def serve_data(self, conn):
        keepalive(conn)
        name = os.path.join(self.rec_dir, time.strftime("bridge_%m%d_%H%M%S.bin"))
        self.rec, self.frames = open(name, "wb"), 0
        while not self.out.empty():
            self.out.get_nowait()          # leftovers meant for the last laptop
        self.data = conn
        log("data link up, saving to " + name)
        try:
            while self.data is conn:
                try:
                    if not conn.recv(4096):
                        break
                except socket.timeout:
                    continue
        except OSError:
            pass
        finally:
            if self.data is conn:
                self.data = None
            conn.close()
            rec, self.rec = self.rec, None
            rec.close()
            log("data link down, %d frames saved in %s" % (self.frames, name))


def listen(port, handler):
    s = socket.socket()
    s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    s.bind(("0.0.0.0", port))
    s.listen(1)
    while True:
        conn, addr = s.accept()
        # one laptop at a time, the newest one wins
        threading.Thread(target=handler, args=(conn,), daemon=True).start()


def quit_nicely(*_):
    raise KeyboardInterrupt


def main():
    a = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    a.add_argument("--port", type=int, default=5000, help="command port, the data port is the next one")
    a.add_argument("--ports", nargs=2, metavar=("COMMAND", "DATA"), help="if it can't find the radar by itself")
    a.add_argument("--recordings", default=os.path.join(HERE, "recordings"))
    a.add_argument("--send", nargs="?", const="/dev/ttyACM0", metavar="PORT", help="send the people to the transmitter ESP32 on this port")
    a.add_argument("--send-log", help="save what the ESP32 prints to this file")
    a.add_argument("--at", nargs=3, type=float, default=run.RADAR_AT, metavar=("X", "Y", "HEADING"))
    o = a.parse_args()
    for s in (signal.SIGTERM, getattr(signal, "SIGHUP", None)):
        if s:
            signal.signal(s, quit_nicely)
    r = told = None
    while not r:
        try:
            r = radar.Radar(*(o.ports or ()))
        except KeyboardInterrupt:
            return 0
        except Exception as e:
            if not told:
                log("waiting for the radar (%s)" % e)
                told = True
            time.sleep(1)
    b = Bridge(r, o.recordings)
    if o.send:
        b.sender = esp32.Sender(o.send, open(o.send_log, "ab") if o.send_log else None)
        threading.Thread(target=b.send_people, args=(tracker.Mount(*o.at),), daemon=True).start()
    for f in (b.read_cli, b.read_data, b.send_data):
        threading.Thread(target=f, daemon=True).start()
    for port, handler in ((o.port, b.serve_cli), (o.port + 1, b.serve_data)):
        threading.Thread(target=listen, args=(port, handler), daemon=True).start()
    try:
        log("waiting for the laptop on ports %d and %d (radar on %s, %s)" % (o.port, o.port + 1, r.cmd.port, r.data.port))
        while not b.lost.wait(1):
            pass
        # the ports get new names after a replug, so starting over is the simplest way to get them back
        log("the radar was unplugged, starting over")
        os.execv(sys.executable, [sys.executable] + sys.argv)
    except KeyboardInterrupt:
        pass
    finally:
        for s in (signal.SIGINT, signal.SIGTERM, getattr(signal, "SIGHUP", None)):
            if s:
                signal.signal(s, signal.SIG_IGN)
        b.cli = b.data = None
        ok = b.stop("bridge closed")
        for p in (r.cmd, r.data):
            p.close()
    # the other threads may still be printing, and python can crash if it shuts down under them,
    # so i flush what's left and leave right away
    sys.stdout.flush()
    sys.stderr.flush()
    os._exit(0 if ok else 2)


if __name__ == "__main__":
    sys.exit(main())
