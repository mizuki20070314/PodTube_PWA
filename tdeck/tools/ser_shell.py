#!/usr/bin/env python3
"""Serial access for the PodTube T-Deck tools.

  open_port()        opens a port with DTR and RTS low. They are set before open(),
                     so opening never resets the board.
  esptool_reset()    the only reset: esptool "flash-id" connects, reads the flash ID
                     and finishes with "Hard resetting via RTS pin", which boots the app.
  SerialHub          a port with a background reader. Everything the board prints
                     is kept in a ring buffer (async logs are never lost), plus
                     send / expect / wait_reply / boot / shot helpers.

CLI:
  python tools/ser_shell.py COM24 --send "KEY CLICK" --wait 3
  python tools/ser_shell.py COM24 --reset             (esptool reset, then the boot log)
  python tools/ser_shell.py COM24                     (interactive)

SHOT pixels are big-endian RGB565 by default; --le decodes the legacy layout.
"""
import argparse
import codecs
import collections
import itertools
import os
import subprocess
import sys
import threading
import time

import serial

HERE = os.path.dirname(os.path.abspath(__file__))
if HERE not in sys.path:
    sys.path.insert(0, HERE)
import shot_codec  # noqa: E402

ESPTOOL = os.environ.get("PODTUBE_ESPTOOL", r"C:\Users\mizuk\.platformio\packages\tool-esptool\esptool.exe")
CHIP = "esp32s3"
BOOT_SETTLE_S = 1.5   # the USB CDC port re-enumerates after a hard reset


def open_port(port, baud=115200, timeout=0.05):
    """Open `port` with DTR and RTS low. Both lines are set before open(), because
    asserting RTS (as a manual pulse would) resets the ESP32-S3."""
    ser = serial.Serial()
    ser.port = port
    ser.baudrate = baud
    ser.timeout = timeout
    ser.dtr = False
    ser.rts = False
    ser.open()
    return ser


def open_port_retry(port, baud=115200, timeout=0.05, tries=20, delay=0.5):
    """open_port() retried for about 10 s, for use right after a reset."""
    last = None
    for _ in range(tries):
        try:
            return open_port(port, baud, timeout)
        except Exception as e:  # pyserial raises SerialException / OSError
            last = e
            time.sleep(delay)
    raise RuntimeError("could not open %s: %s" % (port, last))


def esptool_reset(port, timeout=90.0):
    """Hard-reset the board with esptool and return its output.

    Runs `esptool --chip esp32s3 --port PORT flash-id`: nothing is written. The
    caller must not have `port` open while this runs.
    """
    cmd = [ESPTOOL, "--chip", CHIP, "--port", port, "flash-id"]
    try:
        proc = subprocess.run(cmd, capture_output=True, text=True, encoding="utf-8",
                              errors="replace", timeout=timeout)
    except FileNotFoundError:
        raise RuntimeError("esptool not found: %s (set PODTUBE_ESPTOOL)" % ESPTOOL)
    out = (proc.stdout or "") + (proc.stderr or "")
    if proc.returncode != 0:
        raise RuntimeError("esptool flash-id failed (exit %d):\n%s" % (proc.returncode, out[-800:]))
    if "Hard resetting" not in out:
        print("warning: esptool did not report a hard reset", file=sys.stderr)
    return out


class SerialHub:
    def __init__(self, port, baud=115200, timeout=0.05, ring_size=200000, le=False):
        self.port = port
        self.baud = baud
        self.timeout = timeout
        self.le = le                      # False = SHOT pixels are big-endian (default)
        self._cond = threading.Condition(threading.Lock())
        self._stop = threading.Event()
        self._chunks = collections.deque(maxlen=ring_size)   # decoded text, oldest first
        self._base = 0                    # absolute index of _chunks[0]
        self._raw = bytearray()           # SHOT bytes, filled only while _binary is set
        self._binary = False
        self._decoder = codecs.getincrementaldecoder("utf-8")(errors="replace")
        self.ser = open_port(port, baud, timeout)
        self.thread = None
        self._start_reader()

    # ------------------------------------------------------------ reader
    def _start_reader(self):
        self._stop.clear()
        self.thread = threading.Thread(target=self._reader, args=(self.ser,),
                                       daemon=True, name="serial-reader")
        self.thread.start()

    def _reader(self, ser):
        while not self._stop.is_set():
            try:
                chunk = ser.read(4096)
            except Exception:
                time.sleep(0.1)
                continue
            if not chunk:
                continue
            with self._cond:
                if self._binary:
                    self._raw += chunk
                else:
                    self._add_text(chunk)
                self._cond.notify_all()

    def _add_text(self, data):
        """Append bytes as text. The caller holds self._cond."""
        text = self._decoder.decode(bytes(data))
        if text:
            if len(self._chunks) == self._chunks.maxlen:
                self._base += 1
            self._chunks.append(text)

    def stop(self):
        self._stop.set()
        if self.thread is not None and self.thread is not threading.current_thread():
            self.thread.join(timeout=2.0)
        try:
            self.ser.close()
        except Exception:
            pass

    # ------------------------------------------------------------ text
    def mark(self):
        with self._cond:
            return self._base + len(self._chunks)

    def text_since(self, start):
        with self._cond:
            skip = max(0, start - self._base)
            return "".join(itertools.islice(self._chunks, skip, None))

    def send(self, data):
        if isinstance(data, str):
            data = data.encode("utf-8")
        self.ser.write(data)
        self.ser.flush()

    def expect(self, pattern, timeout=5.0, start=None):
        """Wait until `pattern` appears in the text printed after `start`. Returns (ok, text)."""
        if start is None:
            start = self.mark()
        deadline = time.time() + timeout
        while True:
            tail = self.text_since(start)
            if pattern in tail:
                return True, tail
            if time.time() >= deadline:
                return False, tail
            time.sleep(0.05)

    def wait_reply(self, cmd, timeout=5.0, start=None):
        """Wait for the line 'OK <cmd>' (or an 'ERR <VERB> ...' line) printed after `start`.

        Returns ('OK' | 'ERR' | None, line). None means no reply within `timeout`.
        """
        verb = cmd.split(" ", 1)[0]
        ok_line = "OK " + cmd
        err_prefix = "ERR " + verb
        if start is None:
            start = self.mark()
        deadline = time.time() + timeout
        while True:
            for raw in self.text_since(start).splitlines():
                line = raw.strip()
                if line == ok_line:
                    return "OK", line
                if line == err_prefix or line.startswith(err_prefix + " "):
                    return "ERR", line
            if time.time() >= deadline:
                return None, None
            time.sleep(0.05)

    # ------------------------------------------------------------ reset
    def boot(self, wait=6.0):
        """Hard-reset with esptool, then return the first `wait` seconds of boot log.

        The port is closed while esptool runs and reopened afterwards.
        """
        self.stop()
        error = None
        try:
            esptool_reset(self.port)
        except Exception as e:
            error = e
        time.sleep(BOOT_SETTLE_S)
        self.ser = open_port_retry(self.port, self.baud, timeout=0.1)
        buf = bytearray()
        deadline = time.time() + wait
        while time.time() < deadline:
            try:
                chunk = self.ser.read(4096)
            except Exception:
                break
            if chunk:
                buf += chunk
        with self._cond:
            self._add_text(bytes(buf))
        self.ser.timeout = self.timeout
        self._start_reader()
        if error is not None:
            raise error
        return bytes(buf).decode("utf-8", "replace")

    # ------------------------------------------------------------ screenshot
    def _take_raw(self, timeout):
        with self._cond:
            if not self._raw:
                self._cond.wait(timeout)
            out = bytes(self._raw)
            self._raw.clear()
        return out

    def shot(self, out_path, timeout=30.0, le=None):
        """Send SHOT and read the whole reply (header plus the full body), within `timeout` s.

        Writes the frame to `out_path` as PNG. Returns (w, h, rgb) with packed RGB888 pixels.
        """
        if le is None:
            le = self.le
        parser = shot_codec.ShotParser()
        with self._cond:
            self._raw.clear()
            self._binary = True
        try:
            self.send(b"SHOT\n")
            deadline = time.time() + timeout
            while not parser.done:
                left = deadline - time.time()
                if left <= 0:
                    raise RuntimeError("SHOT incomplete after %.0f s: header=%s, body %d bytes"
                                       % (timeout, parser.header, len(parser.body)))
                chunk = self._take_raw(min(0.5, left))
                if chunk:
                    parser.feed(chunk)
        finally:
            with self._cond:
                self._binary = False
                rest = bytes(self._raw)
                self._raw.clear()
                # Anything that was not frame body is log text: keep it for expect().
                self._add_text(bytes(parser.log) + parser.leftover + rest)
        w, h, bpp = parser.header
        rgb = shot_codec.shot_to_rgb(parser.body, w, h, bpp, le)
        shot_codec.write_png(out_path, w, h, rgb)
        return w, h, rgb


def main():
    ap = argparse.ArgumentParser(description="Serial shell for the T-Deck (debug commands, boot log).")
    ap.add_argument("port")
    ap.add_argument("--baud", type=int, default=115200)
    ap.add_argument("--send", default=None, help="send one line, print the reply, then exit")
    ap.add_argument("--wait", type=float, default=3.0, help="seconds to listen after --send")
    ap.add_argument("--reset", action="store_true",
                    help="hard-reset with esptool first and print the boot log")
    ap.add_argument("--le", action="store_true",
                    help="decode SHOT as little-endian RGB565 (legacy captures)")
    ap.add_argument("--be", action="store_true", help=argparse.SUPPRESS)  # default; old command lines
    args = ap.parse_args()

    hub = SerialHub(args.port, baud=args.baud, le=args.le)
    try:
        if args.reset:
            log = hub.boot(wait=6.0)
            sys.stdout.write(log)
            sys.stdout.flush()
        if args.send is not None:
            start = hub.mark()
            hub.send(args.send + "\n")
            time.sleep(args.wait)
            sys.stdout.write(hub.text_since(start))
            sys.stdout.flush()
        elif not args.reset:
            print("Interactive mode. Type lines to send; Ctrl+C to quit.", file=sys.stderr)
            while True:
                try:
                    line = input("> ")
                except EOFError:
                    break
                start = hub.mark()
                hub.send(line + "\n")
                time.sleep(0.5)
                sys.stdout.write(hub.text_since(start))
                sys.stdout.flush()
    except KeyboardInterrupt:
        pass
    finally:
        hub.stop()


if __name__ == "__main__":
    main()
