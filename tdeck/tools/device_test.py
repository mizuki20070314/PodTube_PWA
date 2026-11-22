#!/usr/bin/env python3
"""Scenario runner for PodTube T-Deck device testing.

Usage:
  python tools/device_test.py COM24 device-tests/tour.txt --out device-shots
  python tools/device_test.py COM24 device-tests/search.txt --le     # legacy little-endian shots

The port is opened with DTR and RTS low, so opening it never resets the board.
Only the `boot` step resets, through esptool (flash-id ends with a hard reset via RTS).
SHOT pixels are big-endian RGB565 unless --le is given.

Scenario lines ('#' starts a comment line; quote arguments that contain spaces):
  boot                        esptool hard reset, then 6 s of boot log
  key NAME|CHAR               one key (KEY): UP DOWN LEFT RIGHT CLICK ENTER BACKSPACE SPACE TAB ESC ...
  keys NAME|CHAR ...          several keys in order (KEYS, at most 24); waits for the board's OK
  text "ASCII text"           type the text (TEXT); spaces become SPACE keys; waits for OK
  open VIDEO_ID               open a video (OPEN)
  nav home|search|library|settings
  search QUERY                open search results for QUERY (SEARCH)
  wait MS
  shot NAME                   SHOT -> <out>/NAME.png (reads the whole body, up to 30 s)
  contact NAME                every shot taken so far -> <out>/NAME.png, 3 columns
  state NAME [key=value ...]  STATE line; key=value must match exactly (screen=HomeScreen)
                              and key>num, key<num, ... compare numbers
  api CMD                     API CMD (debug)
  assert_contains TEXT
  assert_not_contains TEXT [TEXT ...]
  check NAME                  crash signatures since the last check or boot
"""
import argparse
import os
import re
import shlex
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import shot_codec  # noqa: E402
from ser_shell import SerialHub  # noqa: E402

CRASH_SIGNATURES = [
    "Guru Meditation",
    "assert failed",
    "panic",
    "Restarting",
    "LoadProhibited",
    "StoreProhibited",
]

HOOK_REPLY_S = 5.0        # OK/ERR for KEYS, OPEN, NAV, SEARCH
TEXT_REPLY_S = 15.0       # TEXT and long KEYS lines drain through the screens first
SHOT_TIMEOUT_S = 30.0
CONTACT_COLS = 3


def load_steps(path):
    steps = []
    with open(path, encoding="utf-8") as f:
        for raw in f:
            s = raw.strip()
            if not s or s.startswith("#"):
                continue
            steps.append(s)
    return steps


# STATE lines are a growing set of key=value pairs (wifi, busy, stack, screen,
# heap, psram, ...). Parse them as a dict so extra/reordered fields never break
# a scenario.
_FIELD_RE = re.compile(r"([A-Za-z_][A-Za-z0-9_]*)=([^\s]+)")
_ASSERT_RE = re.compile(r"([A-Za-z_][A-Za-z0-9_]*)\s*(>=|<=|==|!=|>|<|=)\s*([^\s]+)")


def parse_state_fields(line):
    fields = dict(_FIELD_RE.findall(line))
    if not fields:
        raise AssertionError("could not parse STATE line: %r" % line)
    return fields


def check_state_assertion(fields, expr, line):
    m = _ASSERT_RE.fullmatch(expr.strip())
    if not m:
        raise AssertionError("bad state assertion %r" % expr)
    key, op, want = m.group(1), m.group(2), m.group(3)
    if key not in fields:
        raise AssertionError("STATE has no field %r (line %r)" % (key, line))
    got = fields[key]
    if op in (">", ">=", "<", "<="):
        try:
            gv = float(got)
            wv = float(want)
        except ValueError:
            raise AssertionError("STATE %s=%r is not numeric (want %s%s)"
                                 % (key, got, op, want))
        ok = {">": gv > wv, ">=": gv >= wv, "<": gv < wv, "<=": gv <= wv}[op]
        if not ok:
            raise AssertionError("STATE %s%s%s failed: got %s" % (key, op, want, got))
    elif op in ("==", "="):
        if got != want:
            raise AssertionError("STATE %s=%s expected, got %s" % (key, want, got))
    elif op == "!=":
        if got == want:
            raise AssertionError("STATE %s unexpectedly == %s" % (key, want))


def run_hook(hub, line, timeout=HOOK_REPLY_S):
    """Send one serial hook line (KEYS, TEXT, OPEN, NAV, SEARCH) and wait for its reply."""
    start = hub.mark()
    hub.send(line + "\n")
    kind, reply = hub.wait_reply(line, timeout=timeout, start=start)
    if kind == "ERR":
        raise AssertionError("board: %s" % reply)
    if kind is None:
        raise AssertionError("no 'OK %s' within %.0f s (firmware without the serial hooks?)"
                             % (line, timeout))
    return reply


def main():
    ap = argparse.ArgumentParser(description="Run a device test scenario on the T-Deck.")
    ap.add_argument("port")
    ap.add_argument("scenario")
    ap.add_argument("--out", default="device-shots")
    ap.add_argument("--baud", type=int, default=115200)
    ap.add_argument("--le", action="store_true",
                    help="decode SHOT as little-endian RGB565 (legacy); default is big-endian")
    ap.add_argument("--be", action="store_true", help=argparse.SUPPRESS)  # default
    args = ap.parse_args()

    out_dir = args.out
    os.makedirs(out_dir, exist_ok=True)

    hub = SerialHub(args.port, baud=args.baud, le=args.le)
    marker = {"idx": hub.mark()}

    def set_marker():
        marker["idx"] = hub.mark()

    def tail_since_marker():
        return hub.text_since(marker["idx"])

    steps = load_steps(args.scenario)
    report = []
    shots = []
    sheets = []
    frames = []          # (name, w, h, rgb) for `contact`
    all_ok = True

    for step in steps:
        detail = ""
        try:
            parts = shlex.split(step)
            if not parts:
                continue
            cmd = parts[0].lower()

            if cmd == "boot":
                hub.boot(wait=6.0)
                time.sleep(1.0)
                set_marker()

            elif cmd == "key":
                if len(parts) != 2:
                    raise ValueError("key takes one key name or character")
                hub.send("KEY %s\n" % parts[1])
                time.sleep(0.15)

            elif cmd == "keys":
                if len(parts) < 2:
                    raise ValueError("keys takes one or more key names or characters")
                run_hook(hub, "KEYS " + " ".join(parts[1:]))

            elif cmd == "text":
                if len(parts) < 2:
                    raise ValueError("text requires a string")
                s = " ".join(parts[1:])
                bad = [c for c in s if not (0x20 <= ord(c) <= 0x7E)]
                if bad:
                    raise ValueError("text is printable ASCII only (got %r)" % bad[0])
                run_hook(hub, ("TEXT " + s).rstrip(), timeout=TEXT_REPLY_S)

            elif cmd == "open":
                if len(parts) != 2:
                    raise ValueError("open takes one video id")
                run_hook(hub, "OPEN " + parts[1])

            elif cmd == "nav":
                if len(parts) != 2:
                    raise ValueError("nav takes home, search, library or settings")
                run_hook(hub, "NAV " + parts[1])

            elif cmd == "search":
                if len(parts) < 2:
                    raise ValueError("search requires a query")
                run_hook(hub, "SEARCH " + " ".join(parts[1:]))

            elif cmd == "wait":
                if len(parts) < 2:
                    raise ValueError("wait requires ms")
                time.sleep(int(parts[1]) / 1000.0)

            elif cmd == "shot":
                if len(parts) < 2:
                    raise ValueError("shot requires a name")
                name = parts[1]
                out_path = os.path.join(out_dir, name + ".png")
                w, h, rgb = hub.shot(out_path, timeout=SHOT_TIMEOUT_S)
                frames.append((name, w, h, rgb))
                shots.append(out_path)
                detail = out_path

            elif cmd == "contact":
                name = parts[1] if len(parts) > 1 else "contact"
                if not frames:
                    raise AssertionError("no shots taken yet")
                cw, ch, rgb = shot_codec.contact_sheet(
                    [(w, h, px) for _, w, h, px in frames], cols=CONTACT_COLS)
                out_path = os.path.join(out_dir, name + ".png")
                shot_codec.write_png(out_path, cw, ch, rgb)
                order = ", ".join("%d=%s" % (i + 1, n) for i, (n, _, _, _) in enumerate(frames))
                sheets.append(out_path)
                detail = "%s [%s]" % (out_path, order)

            elif cmd == "state":
                start = hub.mark()
                hub.send("STATE\n")
                ok, tail = hub.expect("STATE", timeout=5.0, start=start)
                if not ok:
                    raise AssertionError("no STATE line received")
                lines = [ln for ln in tail.splitlines() if ln.strip().startswith("STATE")]
                if not lines:
                    raise AssertionError("no STATE line in output")
                line = lines[-1]
                fields = parse_state_fields(line)
                # Scenario syntax: state <name> [key=value] [key>num] ...
                # Assert ONLY what the scenario names. With no assertions, keep the
                # legacy sanity checks for the fields that are present.
                checks = " ".join(parts[2:])
                if checks.strip():
                    matches = list(_ASSERT_RE.finditer(checks))
                    leftover = _ASSERT_RE.sub("", checks)
                    if not matches or leftover.strip():
                        raise AssertionError("could not parse state assertions: %r" % checks)
                    for m in matches:
                        check_state_assertion(fields, m.group(0), line)
                else:
                    for key, op, limit in (("heap", ">", 200000),
                                           ("psram", ">", 1000000),
                                           ("stack", "<", 8192)):
                        if key in fields:
                            check_state_assertion(fields, "%s%s%d" % (key, op, limit), line)
                detail = " ".join("%s=%s" % (k, v) for k, v in fields.items())

            elif cmd == "api":
                api_cmd = step[4:].strip() if step.lower().startswith("api ") else " ".join(parts[1:])
                hub.send("API %s\n" % api_cmd)
                time.sleep(1.0)

            elif cmd == "assert_contains":
                if len(parts) < 2:
                    raise ValueError("assert_contains requires a substring")
                substr = parts[1]
                if substr not in tail_since_marker():
                    raise AssertionError("expected %r not found in recent output" % substr)

            elif cmd == "assert_not_contains":
                if len(parts) < 2:
                    raise ValueError("assert_not_contains requires at least one substring")
                tail = tail_since_marker()
                for sub in parts[1:]:
                    if sub in tail:
                        raise AssertionError("forbidden %r found in recent output" % sub)

            elif cmd == "check":
                name = parts[1] if len(parts) > 1 else "check"
                tail = tail_since_marker()
                for sig in CRASH_SIGNATURES:
                    if sig in tail:
                        raise AssertionError("crash signature %r found" % sig)
                set_marker()
                detail = name

            else:
                raise ValueError("unknown command: %s" % cmd)

            report.append(("OK", step, detail))

        except Exception as e:
            all_ok = False
            report.append(("FAIL", step, "%s: %s" % (type(e).__name__, e)))

        status, _, d = report[-1]
        line = "[%s] %s" % (status, step)
        if d:
            line += "  -> %s" % d
        print(line, flush=True)

    hub.stop()

    print("")
    ok_count = sum(1 for r in report if r[0] == "OK")
    fail_count = sum(1 for r in report if r[0] == "FAIL")
    print("RESULT: %d OK, %d FAIL" % (ok_count, fail_count))
    if shots:
        print("shots:")
        for p in shots:
            print("  " + p)
    if sheets:
        print("contact sheets:")
        for p in sheets:
            print("  " + p)

    sys.exit(0 if all_ok else 1)


if __name__ == "__main__":
    main()
