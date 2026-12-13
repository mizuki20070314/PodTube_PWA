#!/usr/bin/env python3
"""Remote control of PodTube for iPhone 3G on the device, for tests and screenshots (stdlib only).

    python -I iphone3g\\tools\\ctl.py <command words...> [--shot NAME] [--state] [--udid UDID] [--wait SEC]

It writes one command file per command into /var/mobile/Library/com.podtube.iphone3g/cmd/ over AFC2
(tools/dev.py's helpers), waits until the app has read and removed each file, then, if asked, pulls the
screenshot (shots/NAME.png) or the state (shots/state.json) back into iphone3g/shots/ (git-ignored).

The app only reads the commands when its provisioning file has debug = true (see docs/UI.md).
Commands: shot NAME | tab 0-3 (0 ホーム, 1 ショート, 2 登録チャンネル, 3 マイページ) |
open watch|channel|playlist ID | open search TEXT | open settings | back | scroll DY | tap ROW | play | pause |
seek SEC | state | locksim [SEC] (a lock now, active again after SEC s, default 6) |
orient portrait|left|right (a device turn; left = the home button on the right) | fullscreen on|off | tapfullscreen.
Examples:

    python -I iphone3g\\tools\\ctl.py tab 0 --shot home
    python -I iphone3g\\tools\\ctl.py open watch dQw4w9WgXcQ --shot watch
    python -I iphone3g\\tools\\ctl.py state

Exit code: 0 when every command was consumed (and the output arrived), 1 otherwise.
"""
import argparse
import os
import re
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)  # -I leaves the script directory off sys.path; dev.py is ours, next to this file
import dev  # noqa: E402

BUNDLE = "com.podtube.iphone3g"
SHOTS_LOCAL = os.path.normpath(os.path.join(HERE, "..", "shots"))
NAME_RE = re.compile(r"^[A-Za-z0-9_-]{1,40}$")
POLL = 0.5


def parse_args(argv):
    ap = argparse.ArgumentParser(description="Control PodTube on the iPhone 3G (see docstring).")
    ap.add_argument("command", nargs="+", help="the command, e.g. tab 0, open watch ID, state")
    ap.add_argument("--shot", metavar="NAME", help="after the command, pull shots/NAME.png into iphone3g/shots/")
    ap.add_argument("--state", action="store_true", help="print the state JSON after the command")
    ap.add_argument("--udid", help="the device when more than one is attached")
    ap.add_argument("--wait", type=float, default=30.0, help="seconds to wait for the app (default 30)")
    args = ap.parse_args(argv)
    if args.shot is not None and not NAME_RE.match(args.shot):
        ap.error("--shot NAME must be 1-40 letters, digits, '_' or '-'")
    return args


def next_names(count):
    """File names that sort in the order they were made (the app runs them in name order)."""
    base = int(time.time() * 1000)
    return ["%013d-%03d.txt" % (base, i) for i in range(count)]


def wait_for(deadline, what, check):
    while True:
        value = check()
        if value:
            return value
        if time.time() > deadline:
            raise dev.DevError("timed out waiting for %s" % what)
        time.sleep(POLL)


def run(args):
    lines = [" ".join(args.command)]
    if args.shot is not None:
        lines.append("shot " + args.shot)
    if args.state and lines[0] != "state":
        lines.append("state")
    for line in lines:
        if len(line) > 512 or "\n" in line or "\r" in line:
            raise dev.DevError("a command must be one short line")

    with dev.Device(args.udid) as device:
        with dev.open_afc2(device, "ctl.py") as afc:
            cmd_dir = dev.data_remote(BUNDLE, "cmd")
            shots_dir = dev.data_remote(BUNDLE, "shots")
            dev.ensure_dir(afc, cmd_dir)
            dev.ensure_dir(afc, shots_dir)

            # old outputs go first, so that what we pull is what this run made
            wanted = []
            if args.shot is not None:
                wanted.append(("%s/%s.png" % (shots_dir, args.shot), args.shot + ".png"))
            if args.state or lines[0] == "state":
                wanted.append(("%s/state.json" % shots_dir, "state.json"))
            for remote, _ in wanted:
                if afc.stat(remote) is not None:
                    afc.remove(remote)

            names = next_names(len(lines))
            for name, line in zip(names, lines):
                dev.afc_write_bytes(afc, "%s/%s" % (cmd_dir, name), (line + "\n").encode("utf-8"))
            print("sent: " + " | ".join(lines))

            deadline = time.time() + args.wait

            def consumed():
                left = [n for n in names if n in afc.listdir(cmd_dir)]
                return not left

            try:
                wait_for(deadline, "the app to read the command. Check that debug = true in config.plist, that "
                                   "PodTube is running, and that the folders are owned by mobile: "
                                   "dev.py sh \"chown -R mobile /var/mobile/Library/com.podtube.iphone3g\"",
                         consumed)
            except dev.DevError:
                for name in names:  # do not leave a stale command for a later run
                    if name in afc.listdir(cmd_dir):
                        afc.remove("%s/%s" % (cmd_dir, name))
                raise

            os.makedirs(SHOTS_LOCAL, exist_ok=True)
            for remote, local_name in wanted:
                wait_for(time.time() + args.wait, "the app to write " + local_name,
                         lambda r=remote: afc.stat(r) is not None)
                data = dev.afc_read_bytes(afc, remote)
                if data is None:
                    raise dev.DevError("%s disappeared before it was pulled" % remote)
                local = os.path.join(SHOTS_LOCAL, local_name)
                with open(local + ".part", "wb") as f:
                    f.write(data)
                os.replace(local + ".part", local)
                print("pulled %s (%d bytes)" % (local, len(data)))
                if local_name == "state.json":
                    sys.stdout.write(data.decode("utf-8", "replace") + "\n")
    print("done")
    return 0


def main(argv=None):
    sys.stdout.reconfigure(encoding="utf-8", errors="replace")
    sys.stderr.reconfigure(encoding="utf-8", errors="replace")
    args = parse_args(argv)
    try:
        return run(args)
    except dev.DevError as e:
        print("error: %s" % e, file=sys.stderr)
    except KeyboardInterrupt:
        print("interrupted", file=sys.stderr)
        return 130
    except (OSError, ValueError) as e:
        print("error: %s" % (str(e) or type(e).__name__), file=sys.stderr)
    return 1


if __name__ == "__main__":
    sys.exit(main())
