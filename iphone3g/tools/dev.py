#!/usr/bin/env python3
r"""dev.py - USB tool for the PodTube iPhone 3G port (Windows, Python stdlib only).

Talks to the attached iPhone through Apple Mobile Device Service (usbmuxd on
127.0.0.1:27015) using the existing Windows pair record
(%ProgramData%\Apple\Lockdown\<udid>.plist). Run it with -I:

  python -I tools\dev.py info
  python -I tools\dev.py apps [--all]
  python -I tools\dev.py ls [--afc2] PATH
  python -I tools\dev.py push [--afc2] LOCAL REMOTE
  python -I tools\dev.py pull [--afc2] REMOTE LOCAL
  python -I tools\dev.py rm [--afc2] REMOTE
  python -I tools\dev.py install FILE.ipa
  python -I tools\dev.py uninstall BUNDLE_ID
  python -I tools\dev.py syslog [--grep REGEX] [--seconds N]
  python -I tools\dev.py crashes [--pull DIR] [--grep REGEX]
  python -I tools\dev.py tunnel [--local-port 2222] [--remote-port 22]
  python -I tools\dev.py ssh-setup                  (needs AFC2 = jailbroken)
  python -I tools\dev.py sh [command ...]           (SSH as root, through the tunnel)
  python -I tools\dev.py deploy FILE.ipa|App.app    (AFC2 upload, then SSH steps)
  python -I tools\dev.py launch BUNDLE_ID
  python -I tools\dev.py dataput BUNDLE_ID LOCAL REMOTE_REL   (AFC2)
  python -I tools\dev.py dataget BUNDLE_ID REMOTE_REL LOCAL   (AFC2)

Add --udid UDID when more than one device is attached. See docs/PLAN.md.
"""

import argparse
import contextlib
import os
import plistlib
import posixpath
import re
import shlex
import shutil
import socket
import ssl
import struct
import subprocess
import sys
import tempfile
import threading
import time
import warnings
import zipfile

USBMUXD = ("127.0.0.1", 27015)
LOCKDOWN_PORT = 62078
LABEL = "podtube-dev"
PAIR_DIR = os.path.join(os.environ.get("ProgramData", r"C:\ProgramData"), "Apple", "Lockdown")
# What lockdownd on iOS 4 accepts (see docs/PLAN.md). A modern ClientHello just times out.
LEGACY_CIPHERS = "AES128-SHA:AES256-SHA:DES-CBC3-SHA:@SECLEVEL=0"

AFC_SERVICE = "com.apple.afc"  # media partition (/var/mobile/Media)
AFC2_SERVICE = "com.apple.afc2"  # whole filesystem; jailbroken devices only
CRASH_MOVER = "com.apple.crashreportmover"
CRASH_COPY = "com.apple.crashreportcopymobile"
INSTPROXY = "com.apple.mobile.installation_proxy"
SYSLOG = "com.apple.syslog_relay"
BROWSE_ATTRS = ["CFBundleIdentifier", "CFBundleDisplayName", "ApplicationType", "CFBundleVersion"]
CHUNK = 64 * 1024

# SSH to the phone's OpenSSH (Cydia), through a usbmux tunnel. The key files live in the user's profile.
SSH_PORT = 22
SSH_USER = "root"
HOST_ALIAS = "podtube3g"  # one known_hosts entry, even though the local tunnel port changes
ED25519_NAME = "podtube3g_ed25519"  # tried first
RSA_NAME = "podtube3g_rsa"  # fallback for the phone's old OpenSSH
KNOWN_HOSTS_NAME = "podtube3g_known_hosts"
# Extra options for the phone's old OpenSSH, used with the RSA key. Extend this list if a handshake fails.
LEGACY_SSH_OPTS = [
    "PubkeyAcceptedAlgorithms=+ssh-rsa",
    "HostKeyAlgorithms=+ssh-rsa,ssh-dss",
    "KexAlgorithms=+diffie-hellman-group14-sha1,diffie-hellman-group1-sha1",
    "Ciphers=+aes128-cbc",
]
SSH_HOMES = ("/private/var/root", "/private/var/mobile")  # authorized_keys goes into <home>/.ssh/ (AFC2 paths)
APPS_DIR = "/Applications"
DATA_ROOT = "/private/var/mobile/Library"  # app data lives in <DATA_ROOT>/<bundle-id>/
BUNDLE_RE = re.compile(r"[A-Za-z0-9][A-Za-z0-9._-]*")
NO_SSHD = ("nothing is listening on device port 22, so OpenSSH is not running on the phone. "
           "Jailbreak the phone, install OpenSSH from Cydia, then run ssh-setup.")
MUX_RESULTS = {2: "no such device", 3: "connection refused (nothing is listening on that port)"}


class DevError(Exception):
    """An expected failure: main() prints it as 'error: ...' and exits with 1."""


class ServiceError(DevError):
    def __init__(self, service, code):
        super().__init__("cannot start %s (%s)" % (service, code))
        self.code = code


# ---------------------------------------------------------------- transport

def recv_exact(sock, n):
    parts = []
    while n > 0:
        chunk = sock.recv(min(n, 1 << 20))
        if not chunk:
            raise DevError("connection closed by the device or usbmuxd")
        parts.append(chunk)
        n -= len(chunk)
    return b"".join(parts)


def recv_some(sock, n):
    """Read up to n bytes; stop early on EOF or timeout."""
    buf = b""
    try:
        while len(buf) < n:
            chunk = sock.recv(n - len(buf))
            if not chunk:
                break
            buf += chunk
    except socket.timeout:
        pass
    return buf


def plist_send(sock, obj):
    """lockdownd / installation_proxy framing: 4-byte big-endian length, then an XML plist."""
    data = plistlib.dumps(obj)
    sock.sendall(struct.pack(">I", len(data)) + data)


def plist_recv(sock):
    (length,) = struct.unpack(">I", recv_exact(sock, 4))
    return plistlib.loads(recv_exact(sock, length))


def mux_request(message):
    """One request on a fresh usbmuxd connection. Returns (socket, reply dict)."""
    sock = socket.create_connection(USBMUXD, timeout=10)
    try:
        body = plistlib.dumps(dict({"ClientVersionString": LABEL, "ProgName": LABEL}, **message))
        # usbmuxd header: total length, protocol version 1, message type 8 (plist), tag 1
        sock.sendall(struct.pack("<IIII", 16 + len(body), 1, 8, 1) + body)
        (total,) = struct.unpack("<I", recv_exact(sock, 16)[:4])
        reply = plistlib.loads(recv_exact(sock, total - 16))
    except BaseException:
        sock.close()
        raise
    return sock, reply


def list_devices():
    try:
        sock, reply = mux_request({"MessageType": "ListDevices"})
    except OSError as e:
        raise DevError("cannot reach usbmuxd at 127.0.0.1:27015 (%s); is Apple Mobile Device Service running?" % e)
    sock.close()
    return reply.get("DeviceList", [])


def mux_connect(device_id, port, timeout):
    """Tunnel to a device port. usbmuxd wants the port in network byte order."""
    sock, reply = mux_request({"MessageType": "Connect", "DeviceID": device_id,
                               "PortNumber": socket.htons(port)})
    if reply.get("Number") != 0:
        sock.close()
        code = reply.get("Number")
        raise DevError("usbmuxd could not connect to device port %d: %s (Number=%s)"
                       % (port, MUX_RESULTS.get(code, "failed"), code))
    sock.settimeout(timeout)
    return sock


def select_device(want_udid):
    """Return (usbmux DeviceID, UDID) of the attached device (or the one matching --udid)."""
    found = []
    for dev in list_devices():
        udid = dev.get("Properties", {}).get("SerialNumber", "")
        if want_udid is None or udid.lower() == want_udid.lower():
            found.append((dev["DeviceID"], udid))
    if not found:
        raise DevError("no device attached" + (" with UDID %s" % want_udid if want_udid else ""))
    if len(found) > 1:
        raise DevError("%d devices attached; choose one with --udid" % len(found))
    return found[0]


def load_pair_record(udid):
    path = os.path.join(PAIR_DIR, udid + ".plist")
    try:
        with open(path, "rb") as f:
            pair = plistlib.load(f)
    except FileNotFoundError:
        raise DevError("no pair record at %s (pair the device with iTunes first)" % path) from None
    for key in ("HostID", "HostCertificate", "HostPrivateKey"):
        if key not in pair:
            raise DevError("pair record %s has no %s" % (path, key))
    return pair


def legacy_tls_context(certfile, keyfile):
    """TLS client context for lockdownd and iOS 4 services: TLS 1.0 only, legacy cipher list."""
    with warnings.catch_warnings():
        # Python deprecates TLSv1, but iOS 4 only speaks TLS 1.0, so this is deliberate.
        warnings.simplefilter("ignore", DeprecationWarning)
        ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_CLIENT)
        ctx.check_hostname = False
        ctx.verify_mode = ssl.CERT_NONE
        ctx.minimum_version = ssl.TLSVersion.MINIMUM_SUPPORTED
        ctx.maximum_version = ssl.TLSVersion.TLSv1
        ctx.options |= getattr(ssl, "OP_NO_TICKET", 0) | getattr(ssl, "OP_LEGACY_SERVER_CONNECT", 0x4)
        ctx.set_ciphers(LEGACY_CIPHERS)
        ctx.load_cert_chain(certfile, keyfile)
    return ctx


class Device:
    """The attached iPhone plus its lockdownd session. Use as a context manager."""

    def __init__(self, want_udid=None):
        self.device_id, self.udid = select_device(want_udid)
        self.pair = load_pair_record(self.udid)
        self._sockets = []
        self._lockdown = None
        self._tls = None

    def __enter__(self):
        return self

    def __exit__(self, *exc_info):
        for sock in self._sockets:
            with contextlib.suppress(OSError):
                sock.close()
        return False

    def _keep(self, sock):
        self._sockets.append(sock)
        return sock

    def _wrap_tls(self, sock):
        if self._tls is None:
            # The host cert/key only need to exist while OpenSSL loads them; the
            # temp dir is deleted straight after. Nothing is written into the repo.
            tmp = tempfile.mkdtemp(prefix="podtube-dev-")
            try:
                cert = os.path.join(tmp, "host_cert.pem")
                key = os.path.join(tmp, "host_key.pem")
                with open(cert, "wb") as f:
                    f.write(self.pair["HostCertificate"])
                with open(key, "wb") as f:
                    f.write(self.pair["HostPrivateKey"])
                self._tls = legacy_tls_context(cert, key)
            finally:
                shutil.rmtree(tmp, ignore_errors=True)
        return self._keep(self._tls.wrap_socket(sock))

    def lockdown(self):
        """The lockdownd session socket (TLS after StartSession), started on first use."""
        if self._lockdown is None:
            sock = self._keep(mux_connect(self.device_id, LOCKDOWN_PORT, 30))
            plist_send(sock, {"Request": "StartSession", "HostID": self.pair["HostID"],
                              "SystemBUID": self.pair.get("SystemBUID", ""), "Label": LABEL})
            reply = plist_recv(sock)
            if "Error" in reply:
                raise DevError("lockdownd StartSession: %s" % reply["Error"])
            if reply.get("EnableSessionSSL"):
                sock = self._wrap_tls(sock)
            self._lockdown = sock
        return self._lockdown

    def get_value(self, key=None, domain=None):
        sock = self.lockdown()
        request = {"Request": "GetValue", "Label": LABEL}
        if key is not None:
            request["Key"] = key
        if domain is not None:
            request["Domain"] = domain
        plist_send(sock, request)
        reply = plist_recv(sock)
        if "Error" in reply:
            raise DevError("lockdownd GetValue %s: %s" % (key or domain, reply["Error"]))
        return reply.get("Value")

    def service(self, name, timeout=60):
        """Start a lockdownd service and connect to it (wrapped in TLS if the service asks)."""
        sock = self.lockdown()
        plist_send(sock, {"Request": "StartService", "Service": name, "Label": LABEL})
        reply = plist_recv(sock)
        if "Error" in reply or "Port" not in reply:
            raise ServiceError(name, reply.get("Error", "no Port in reply"))
        conn = self._keep(mux_connect(self.device_id, reply["Port"], timeout))
        if reply.get("EnableServiceSSL"):
            conn = self._wrap_tls(conn)
        return conn

    @contextlib.contextmanager
    def afc(self, service=AFC_SERVICE):
        try:
            sock = self.service(service, timeout=120)
        except ServiceError as e:
            hint = " (afc2 needs a jailbroken device)" if service == AFC2_SERVICE else ""
            raise DevError(str(e) + hint) from None
        try:
            yield AFC(sock)
        finally:
            sock.close()


# ---------------------------------------------------------------- AFC

AFC_MAGIC = b"CFA6LPAA"
# magic, entire length (header included), this packet's length, packet number, opcode
AFC_HEADER = struct.Struct("<8sQQQQ")
OP_STATUS, OP_DATA, OP_READ_DIR = 1, 2, 3
OP_REMOVE_PATH, OP_MAKE_DIR, OP_GET_FILE_INFO = 8, 9, 10
OP_FILE_OPEN, OP_FILE_OPEN_RES, OP_FILE_READ, OP_FILE_WRITE, OP_FILE_CLOSE = 13, 14, 15, 16, 20
MODE_READ = 1
MODE_WRITE = 3  # the spec's "w+" (create/truncate); we only ever write with it
ERR_NOT_FOUND, ERR_END_OF_DATA = 8, 14
AFC_ERRORS = {
    1: "unknown error", 2: "invalid operation header", 3: "no resources", 4: "read error",
    5: "write error", 6: "unknown packet type", 7: "invalid argument", 8: "no such file or directory",
    9: "is a directory", 10: "permission denied", 11: "service not connected", 12: "operation timed out",
    13: "too much data", 14: "end of data", 15: "operation not supported", 16: "already exists",
    17: "object busy", 18: "no space left on device", 19: "operation would block", 20: "I/O error",
    21: "operation interrupted", 22: "operation in progress", 23: "internal error",
    30: "mux error", 31: "out of memory", 32: "not enough data", 33: "directory not empty",
}


class AFCError(DevError):
    def __init__(self, what, code):
        super().__init__("%s: %s (AFC status %d)" % (what, AFC_ERRORS.get(code, "unknown error"), code))
        self.code = code


def cstr(path):
    """AFC paths travel as NUL-terminated UTF-8."""
    return path.encode("utf-8", "surrogateescape") + b"\0"


class AFC:
    """Minimal AFC client: the file protocol behind com.apple.afc, afc2 and crashreportcopymobile."""

    def __init__(self, sock):
        self.sock = sock
        self.seq = 0

    def _call(self, what, op, data=b"", payload=b""):
        """Send one request. Returns the body of a DATA / FILE_OPEN_RES reply, or b"" for a
        successful STATUS reply. Opcode 14 is FILE_OPEN_RES (the handle), not the END_OF_DATA status."""
        self.seq += 1
        this_len = AFC_HEADER.size + len(data)
        self.sock.sendall(AFC_HEADER.pack(AFC_MAGIC, this_len + len(payload), this_len, self.seq, op)
                          + data + payload)
        magic, entire, _this, _seq, rop = AFC_HEADER.unpack(recv_exact(self.sock, AFC_HEADER.size))
        if magic != AFC_MAGIC or entire < AFC_HEADER.size:
            raise DevError("%s: malformed AFC reply" % what)
        body = recv_exact(self.sock, entire - AFC_HEADER.size)
        if rop == OP_STATUS:
            code = struct.unpack_from("<Q", body)[0] if len(body) >= 8 else 1
            if code:
                raise AFCError(what, code)
            return b""
        if rop in (OP_DATA, OP_FILE_OPEN_RES):
            return body
        raise DevError("%s: unexpected AFC reply opcode %d" % (what, rop))

    def stat(self, path):
        """GET_FILE_INFO as a dict of strings, or None if the path does not exist."""
        try:
            body = self._call("stat %s" % path, OP_GET_FILE_INFO, cstr(path))
        except AFCError as e:
            if e.code == ERR_NOT_FOUND:
                return None
            raise
        parts = body.split(b"\0")  # key, value, key, value, ... (trailing NUL)
        return {k.decode("utf-8", "surrogateescape"): v.decode("utf-8", "surrogateescape")
                for k, v in zip(parts[0::2], parts[1::2])}

    def listdir(self, path):
        body = self._call("list %s" % path, OP_READ_DIR, cstr(path))
        names = [n.decode("utf-8", "surrogateescape") for n in body.split(b"\0") if n]
        return [n for n in names if n not in (".", "..")]

    def open(self, path, mode):
        body = self._call("open %s" % path, OP_FILE_OPEN, struct.pack("<Q", mode) + cstr(path))
        if len(body) < 8:
            raise DevError("open %s: device returned no file handle" % path)
        return struct.unpack_from("<Q", body)[0]

    def read(self, handle, size):
        try:
            return self._call("read", OP_FILE_READ, struct.pack("<QQ", handle, size))
        except AFCError as e:
            if e.code == ERR_END_OF_DATA:
                return b""
            raise

    def write(self, handle, data):
        self._call("write", OP_FILE_WRITE, struct.pack("<Q", handle), data)

    def close_handle(self, handle):
        self._call("close", OP_FILE_CLOSE, struct.pack("<Q", handle))

    def remove(self, path):
        self._call("remove %s" % path, OP_REMOVE_PATH, cstr(path))

    def mkdir(self, path):
        self._call("mkdir %s" % path, OP_MAKE_DIR, cstr(path))


def is_dir(info):
    return info.get("st_ifmt") == "S_IFDIR"


def file_size(info):
    return int(info.get("st_size", "0"))


def remote_path(p):
    """Absolute, normalised AFC path with forward slashes."""
    return posixpath.normpath("/" + p.replace("\\", "/").lstrip("/"))


def _progress(label, done, total):
    if sys.stderr.isatty() and total:
        sys.stderr.write("\r%s %3d%%" % (label, done * 100 // total))
        sys.stderr.flush()


def _progress_end():
    if sys.stderr.isatty():
        sys.stderr.write("\n")


def afc_push(afc, local, remote, quiet=False):
    """Upload a local file in CHUNK pieces. Returns the number of bytes sent."""
    total = os.path.getsize(local)
    handle = afc.open(remote, MODE_WRITE)
    sent = 0
    try:
        with open(local, "rb") as src:
            while True:
                chunk = src.read(CHUNK)
                if not chunk:
                    break
                afc.write(handle, chunk)
                sent += len(chunk)
                if not quiet:
                    _progress("uploading", sent, total)
    except BaseException:
        with contextlib.suppress(DevError, OSError):
            afc.close_handle(handle)
        raise
    afc.close_handle(handle)
    if not quiet:
        _progress_end()
    return sent


def afc_pull(afc, remote, local, size):
    """Download a remote file (written via local.part, then renamed). Returns bytes read."""
    handle = afc.open(remote, MODE_READ)
    part = local + ".part"
    got = 0
    try:
        with open(part, "wb") as dst:
            while got < size:
                chunk = afc.read(handle, min(CHUNK, size - got))
                if not chunk:
                    break
                dst.write(chunk)
                got += len(chunk)
                _progress("downloading", got, size)
    except BaseException:
        with contextlib.suppress(DevError, OSError):
            afc.close_handle(handle)
        with contextlib.suppress(OSError):
            os.remove(part)
        raise
    afc.close_handle(handle)
    _progress_end()
    if got != size:
        with contextlib.suppress(OSError):
            os.remove(part)
        raise DevError("short read of %s: got %d of %d bytes" % (remote, got, size))
    os.replace(part, local)
    return got


def walk_files(afc, root="/"):
    """Every regular file below root as (absolute path, size), sorted."""
    found, todo = [], [root]
    while todo:
        folder = todo.pop()
        for name in afc.listdir(folder):
            path = posixpath.join(folder, name)
            info = afc.stat(path) or {}
            if is_dir(info):
                todo.append(path)
            else:
                found.append((path, file_size(info)))
    return sorted(found)


# ---------------------------------------------------------------- installation_proxy

def browse_apps(dev, app_type):
    sock = dev.service(INSTPROXY, timeout=120)
    try:
        plist_send(sock, {"Command": "Browse", "ClientOptions": {
            "ApplicationType": app_type, "ReturnAttributes": BROWSE_ATTRS}})
        apps = []
        while True:
            msg = plist_recv(sock)
            if "Error" in msg:
                raise DevError("Browse failed: %s" % msg["Error"])
            apps.extend(msg.get("CurrentList", []))
            if msg.get("Status") == "Complete":
                return apps
    finally:
        sock.close()


def instproxy_run(dev, request):
    """Run Install/Uninstall, printing progress until Complete. Raises DevError on Error."""
    sock = dev.service(INSTPROXY, timeout=600)
    try:
        plist_send(sock, request)
        shown = None
        while True:
            msg = plist_recv(sock)
            if "Error" in msg:
                detail = msg.get("ErrorDescription")
                raise DevError("%s failed: %s%s" % (request["Command"], msg["Error"],
                                                    ": " + detail if detail else ""))
            status, pct = msg.get("Status"), msg.get("PercentComplete")
            if status is not None and (status, pct) != shown:
                shown = (status, pct)
                print("  %s %s" % ("" if pct is None else "%3s%%" % pct, status), flush=True)
            if status == "Complete":
                return
    finally:
        sock.close()


def read_ipa_bundle_id(path):
    if not zipfile.is_zipfile(path):
        raise DevError("%s is not a zip archive (not an .ipa)" % path)
    with zipfile.ZipFile(path) as z:
        plists = [n for n in z.namelist() if re.fullmatch(r"Payload/[^/]+\.app/Info\.plist", n)]
        if len(plists) != 1:
            raise DevError("%s: expected one Payload/*.app/Info.plist, found %d" % (path, len(plists)))
        info = plistlib.loads(z.read(plists[0]))
    return info.get("CFBundleIdentifier", "?")


def cleanup_staged(dev, staged, remove_dir):
    """Delete the uploaded IPA (and /PublicStaging if this run created it). Never masks the real error."""
    try:
        with dev.afc() as afc:
            if afc.stat(staged) is not None:
                afc.remove(staged)
                print("removed staged copy %s" % staged)
            if remove_dir:
                afc.remove("/PublicStaging")
                print("removed /PublicStaging (created by this run)")
    except (DevError, OSError) as e:
        print("warning: cleanup of %s failed: %s" % (staged, e), file=sys.stderr)


# ---------------------------------------------------------------- helpers for commands

def compile_grep(pattern):
    if pattern is None:
        return None
    try:
        return re.compile(pattern)
    except re.error as e:
        raise DevError("bad regex %r: %s" % (pattern, e)) from None


def gb(n):
    return "?" if n is None else "%.2f GB" % (int(n) / 1e9)


def fmt_entry(name, info):
    kind = {"S_IFDIR": "d", "S_IFLNK": "l"}.get(info.get("st_ifmt"), "-")
    size = "" if kind == "d" else str(file_size(info))
    return "%s %12s  %s%s" % (kind, size, name, "/" if kind == "d" else "")


def safe_name(part):
    """Replace characters that Windows file names cannot contain."""
    return re.sub(r'[<>:"|?*\x00-\x1f]', "_", part)


def local_for(base, remote):
    """Map an AFC path to a Windows-safe local path under base."""
    return os.path.join(base, *[safe_name(s) for s in remote.split("/") if s])


def afc_service(args):
    return AFC2_SERVICE if args.afc2 else AFC_SERVICE


# ---------------------------------------------------------------- commands

def cmd_info(dev, args):
    disk = dev.get_value(domain="com.apple.disk_usage") or {}
    rows = [
        ("DeviceName", dev.get_value("DeviceName")),
        ("ProductType", dev.get_value("ProductType")),
        ("HardwareModel", dev.get_value("HardwareModel")),
        ("ProductVersion", dev.get_value("ProductVersion")),
        ("BuildVersion", dev.get_value("BuildVersion")),
        ("UniqueDeviceID", dev.get_value("UniqueDeviceID")),
        ("CPUArchitecture", dev.get_value("CPUArchitecture")),
        ("DataDisk free", "%s of %s" % (gb(disk.get("TotalDataAvailable")), gb(disk.get("TotalDataCapacity")))),
    ]
    try:
        dev.service(AFC2_SERVICE, timeout=10).close()
        jailbreak = "available (whole filesystem via --afc2)"
    except ServiceError as e:
        jailbreak = "not available (%s)" % e.code
    cydia = any(a.get("CFBundleIdentifier") == "com.saurik.Cydia" for a in browse_apps(dev, "Any"))
    rows += [("afc2 service", jailbreak), ("Cydia", "installed" if cydia else "not installed")]
    for label, value in rows:
        print("%-18s %s" % (label + ":", value))
    return 0


def cmd_apps(dev, args):
    apps = browse_apps(dev, "Any" if args.all else "User")
    apps.sort(key=lambda a: (a.get("ApplicationType", ""), a.get("CFBundleIdentifier", "")))
    print("%-7s %-42s %-24s %s" % ("TYPE", "BUNDLE ID", "NAME", "VERSION"))
    for a in apps:
        print("%-7s %-42s %-24s %s" % (a.get("ApplicationType", "?"), a.get("CFBundleIdentifier", "?"),
                                       a.get("CFBundleDisplayName", ""), a.get("CFBundleVersion", "")))
    print("%d app(s)" % len(apps))
    return 0


def cmd_ls(dev, args):
    path = remote_path(args.path)
    with dev.afc(afc_service(args)) as afc:
        info = afc.stat(path)
        if info is None:
            raise DevError("%s: no such file or directory" % path)
        if not is_dir(info):
            print(fmt_entry(posixpath.basename(path), info))
            return 0
        for name in sorted(afc.listdir(path), key=str.lower):
            print(fmt_entry(name, afc.stat(posixpath.join(path, name)) or {}))
    return 0


def cmd_push(dev, args):
    if not os.path.isfile(args.local):
        raise DevError("not a file: %s" % args.local)
    remote = remote_path(args.remote)
    with dev.afc(afc_service(args)) as afc:
        info = afc.stat(remote)
        if info is not None and is_dir(info):
            remote = posixpath.join(remote, os.path.basename(args.local))
        sent = afc_push(afc, args.local, remote)
        got = file_size(afc.stat(remote) or {})
    if got != sent:
        raise DevError("size mismatch after upload: sent %d bytes, device reports %d" % (sent, got))
    print("pushed %d bytes -> %s" % (sent, remote))
    return 0


def cmd_pull(dev, args):
    remote = remote_path(args.remote)
    local = args.local
    with dev.afc(afc_service(args)) as afc:
        info = afc.stat(remote)
        if info is None:
            raise DevError("%s: no such file or directory" % remote)
        if is_dir(info):
            raise DevError("%s is a directory; pull works on single files" % remote)
        if os.path.isdir(local):
            local = os.path.join(local, posixpath.basename(remote))
        got = afc_pull(afc, remote, local, file_size(info))
    print("pulled %d bytes -> %s" % (got, local))
    return 0


def cmd_rm(dev, args):
    remote = remote_path(args.remote)
    if remote == "/":
        raise DevError("refusing to remove the device root")
    with dev.afc(afc_service(args)) as afc:
        if afc.stat(remote) is None:
            raise DevError("%s: no such file or directory" % remote)
        afc.remove(remote)
    print("removed %s" % remote)
    return 0


def cmd_install(dev, args):
    if not os.path.isfile(args.ipa):
        raise DevError("no such file: %s" % args.ipa)
    name = os.path.basename(args.ipa)
    bundle_id = read_ipa_bundle_id(args.ipa)
    staged = "/PublicStaging/" + name
    print("installing %s (%s)" % (name, bundle_id))
    made_dir = False
    try:
        with dev.afc() as afc:
            if afc.stat("/PublicStaging") is None:
                afc.mkdir("/PublicStaging")
                made_dir = True
            size = afc_push(afc, args.ipa, staged)
        print("uploaded %d bytes to %s" % (size, staged))
        instproxy_run(dev, {"Command": "Install", "PackagePath": "PublicStaging/" + name,
                            "ClientOptions": {"PackageType": "Developer"}})
    finally:
        cleanup_staged(dev, staged, made_dir)
    print("installed %s" % bundle_id)
    return 0


def cmd_uninstall(dev, args):
    instproxy_run(dev, {"Command": "Uninstall", "ApplicationIdentifier": args.bundle_id})
    print("uninstalled %s" % args.bundle_id)
    return 0


def cmd_syslog(dev, args):
    rx = compile_grep(args.grep)
    sock = dev.service(SYSLOG, timeout=0.5)
    deadline = None if args.seconds is None else time.monotonic() + args.seconds
    pending = b""
    try:
        while deadline is None or time.monotonic() < deadline:
            try:
                data = sock.recv(65536)
            except socket.timeout:
                continue
            if not data:
                print("(syslog_relay closed by the device)", file=sys.stderr)
                break
            *messages, pending = (pending + data).split(b"\0")  # messages are NUL-terminated
            for raw in messages:
                line = raw.decode("utf-8", "replace").rstrip("\r\n")
                if line and (rx is None or rx.search(line)):
                    print(line, flush=True)
    except KeyboardInterrupt:
        pass
    finally:
        sock.close()
    return 0


def cmd_crashes(dev, args):
    rx = compile_grep(args.grep)
    # The mover moves new reports into the copy-able area and answers "ping" when done.
    mover = dev.service(CRASH_MOVER, timeout=20)
    try:
        ping = recv_some(mover, 4)
    finally:
        mover.close()
    if ping != b"ping":
        print("warning: crashreportmover answered %r, expected b'ping'" % ping, file=sys.stderr)
    with dev.afc(CRASH_COPY) as afc:
        files = [(p, n) for p, n in walk_files(afc) if rx is None or rx.search(p)]
        if not files:
            print("no crash reports")
        for p, n in files:
            print("%10d  %s" % (n, p))
        print("%d file(s)" % len(files))
        if args.pull:
            for p, n in files:
                local = local_for(args.pull, p)
                os.makedirs(os.path.dirname(local), exist_ok=True)
                afc_pull(afc, p, local, n)
                print("pulled %s -> %s" % (p, local))
    return 0


# ---------------------------------------------------------------- tunnel (usbmux TCP forwarder)

def relay(a, b):
    """Copy bytes both ways between two sockets. When either side ends, both are shut down and closed."""

    def cut():
        # On Windows shutdown() does NOT wake a recv() blocked in the other pump, but close() does.
        for s in (a, b):
            with contextlib.suppress(OSError):
                s.shutdown(socket.SHUT_RDWR)  # sends FIN to the peer first
            with contextlib.suppress(OSError):
                s.close()

    def pump(src, dst):
        try:
            while True:
                data = src.recv(65536)
                if not data:
                    break
                dst.sendall(data)
        except OSError:
            pass
        finally:
            cut()

    other = threading.Thread(target=pump, args=(b, a), daemon=True)
    other.start()
    pump(a, b)
    other.join()
    for s in (a, b):
        with contextlib.suppress(OSError):
            s.close()


class Tunnel:
    """usbmux TCP forwarder, like iproxy: 127.0.0.1:<local_port> -> device:<remote_port>.

    Each client connection gets its own usbmux connection to the device port.
    local_port=0 picks a free port; the one in use is in .port.
    """

    def __init__(self, device_id, local_port, remote_port):
        self.device_id = device_id
        self.remote_port = remote_port
        self._stop = threading.Event()
        self._listener = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        try:
            self._listener.bind(("127.0.0.1", local_port))
        except OSError as e:
            self._listener.close()
            raise DevError("cannot listen on 127.0.0.1:%d (%s); pick another --local-port"
                           % (local_port, e)) from None
        self._listener.listen(16)
        self._listener.settimeout(0.5)  # so Ctrl+C and close() are noticed promptly
        self.port = self._listener.getsockname()[1]

    def serve(self):
        """Accept clients until close() is called (or Ctrl+C in the main thread)."""
        while not self._stop.is_set():
            try:
                client, _addr = self._listener.accept()
            except socket.timeout:
                continue
            except OSError:
                break  # the listener was closed
            threading.Thread(target=self._handle, args=(client,), daemon=True).start()

    def close(self):
        self._stop.set()
        with contextlib.suppress(OSError):
            self._listener.close()

    def _handle(self, client):
        try:
            device = mux_connect(self.device_id, self.remote_port, None)
        except (DevError, OSError) as e:
            print("tunnel: %s; dropping that connection" % e, file=sys.stderr, flush=True)
            client.close()
            return
        with contextlib.suppress(OSError):
            client.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
        client.settimeout(None)
        relay(client, device)


@contextlib.contextmanager
def tunnel_to_device(dev, local_port=0, remote_port=SSH_PORT):
    """Run a Tunnel in a background thread for the duration of the with-block."""
    tun = Tunnel(dev.device_id, local_port, remote_port)
    worker = threading.Thread(target=tun.serve, daemon=True)
    worker.start()
    try:
        yield tun
    finally:
        tun.close()
        worker.join(timeout=3)


def device_port_open(dev, port):
    """True if the device accepts a usbmux connection on this port, i.e. something is listening."""
    try:
        mux_connect(dev.device_id, port, 10).close()
        return True
    except (DevError, OSError):
        return False


# ---------------------------------------------------------------- AFC2 gate and AFC file helpers

@contextlib.contextmanager
def open_afc2(dev, purpose):
    """An AFC2 (whole filesystem) session, or a clear error when the phone is not jailbroken."""
    try:
        sock = dev.service(AFC2_SERVICE, timeout=120)
    except ServiceError as e:
        raise DevError("%s needs com.apple.afc2 (whole-filesystem AFC), which the phone does not offer (%s). "
                       "Jailbreak the phone first. Nothing was changed." % (purpose, e.code)) from None
    try:
        yield AFC(sock)
    finally:
        sock.close()


def check_afc2(dev, purpose):
    """Fail early (before anything else happens) when AFC2 is not available."""
    with open_afc2(dev, purpose):
        pass


def ensure_dir(afc, path):
    """mkdir -p over AFC."""
    current = ""
    for part in (p for p in path.split("/") if p):
        current += "/" + part
        info = afc.stat(current)
        if info is None:
            afc.mkdir(current)
        elif not is_dir(info):
            raise DevError("%s exists and is not a directory" % current)


def afc_read_bytes(afc, path):
    """The whole remote file as bytes, or None if it does not exist."""
    info = afc.stat(path)
    if info is None:
        return None
    if is_dir(info):
        raise DevError("%s is a directory" % path)
    size = file_size(info)
    handle = afc.open(path, MODE_READ)
    data = bytearray()
    try:
        while len(data) < size:
            chunk = afc.read(handle, min(CHUNK, size - len(data)))
            if not chunk:
                break
            data += chunk
    except BaseException:
        with contextlib.suppress(DevError, OSError):
            afc.close_handle(handle)
        raise
    afc.close_handle(handle)
    if len(data) != size:
        raise DevError("short read of %s: got %d of %d bytes" % (path, len(data), size))
    return bytes(data)


def afc_write_bytes(afc, path, data):
    """Create or truncate a remote file and write data into it."""
    handle = afc.open(path, MODE_WRITE)
    try:
        for i in range(0, len(data), CHUNK):
            afc.write(handle, data[i:i + CHUNK])
    except BaseException:
        with contextlib.suppress(DevError, OSError):
            afc.close_handle(handle)
        raise
    afc.close_handle(handle)


def afc_rmtree(afc, path):
    """rm -rf over AFC. A missing path is not an error."""
    info = afc.stat(path)
    if info is None:
        return
    if is_dir(info):
        for name in afc.listdir(path):
            afc_rmtree(afc, posixpath.join(path, name))
    afc.remove(path)


def afc_upload_tree(afc, local_dir, remote_dir):
    """Mirror a local directory into remote_dir, checking each file's size. Returns (files, bytes)."""
    ensure_dir(afc, remote_dir)
    files = total = 0
    for root, _dirs, names in os.walk(local_dir):
        rel = os.path.relpath(root, local_dir).replace(os.sep, "/")
        remote_sub = remote_dir if rel == "." else posixpath.join(remote_dir, rel)
        ensure_dir(afc, remote_sub)
        for name in names:
            remote_file = posixpath.join(remote_sub, name)
            size = afc_push(afc, os.path.join(root, name), remote_file, quiet=True)
            got = file_size(afc.stat(remote_file) or {})
            if got != size:
                raise DevError("size mismatch for %s: sent %d bytes, device has %d" % (remote_file, size, got))
            files += 1
            total += size
    return files, total


# ---------------------------------------------------------------- SSH keys and the SSH client

def ssh_dir():
    """The user's .ssh folder (PODTUBE_SSH_DIR overrides it, for tests)."""
    return os.environ.get("PODTUBE_SSH_DIR") or os.path.join(os.path.expanduser("~"), ".ssh")


def find_exe(name):
    """Full path of a Windows OpenSSH tool (ssh, ssh-keygen)."""
    path = shutil.which(name)
    if path is None:
        candidate = os.path.join(os.environ.get("SystemRoot", r"C:\Windows"), "System32", "OpenSSH", name + ".exe")
        if os.path.exists(candidate):
            return candidate
        raise DevError("%s.exe not found; install the Windows OpenSSH client (Settings > Optional features)" % name)
    return path


def run_quiet(argv):
    result = subprocess.run(argv, stdin=subprocess.DEVNULL, capture_output=True, encoding="utf-8", errors="replace")
    if result.returncode != 0:
        raise DevError("%s failed: %s" % (os.path.basename(argv[0]), (result.stderr or result.stdout).strip()))
    return result.stdout


def ensure_ssh_keys():
    """Create the ed25519 key and the RSA 2048 fallback once (no passphrase).

    Returns {"ed25519": (private path, public line), "rsa": (...)}.
    """
    folder = ssh_dir()
    os.makedirs(folder, exist_ok=True)
    keys = {}
    for kind, name, keygen_args in (("ed25519", ED25519_NAME, ["-t", "ed25519"]),
                                    ("rsa", RSA_NAME, ["-t", "rsa", "-b", "2048"])):
        private = os.path.join(folder, name)
        public = private + ".pub"
        if not os.path.exists(private):
            if os.path.exists(public):
                os.remove(public)  # orphaned half of an earlier run; ssh-keygen would ask to overwrite it
            run_quiet([find_exe("ssh-keygen")] + keygen_args + ["-N", "", "-C", "podtube-3g", "-f", private])
            print("created %s" % private)
        elif not os.path.exists(public):
            with open(public, "w", encoding="ascii", newline="\n") as f:
                f.write(run_quiet([find_exe("ssh-keygen"), "-y", "-f", private]))
        with open(public, encoding="ascii") as f:
            line = f.read().strip()
        if not line.startswith("ssh-"):
            raise DevError("unexpected public key format in %s" % public)
        keys[kind] = (private, line)
    return keys


def merge_authorized_keys(existing, public_lines):
    """Append each public key line unless its key blob is already present.

    Returns (new text, lines actually added). Pure function, so it can be tested without a device.
    """
    present = existing.splitlines()
    added = []
    for line in public_lines:
        line = line.strip()
        parts = line.split()
        if len(parts) < 2:
            raise DevError("not a public key line: %r" % line[:40])
        blob = parts[1]
        if any(blob in have for have in present):
            continue
        present.append(line)
        added.append(line)
    if not added:
        return existing, []
    text = existing
    if text and not text.endswith("\n"):
        text += "\n"
    return text + "".join(line + "\n" for line in added), added


def install_authorized_keys(afc, public_lines, homes=SSH_HOMES):
    """Add the public keys to <home>/.ssh/authorized_keys for each home. Returns one report line per home."""
    report = []
    for home in homes:
        folder = home + "/.ssh"
        path = folder + "/authorized_keys"
        ensure_dir(afc, folder)
        old = afc_read_bytes(afc, path)
        text = old.decode("utf-8", "replace") if old else ""
        new_text, added = merge_authorized_keys(text, public_lines)
        if old is None or added:
            afc_write_bytes(afc, path, new_text.encode("utf-8"))
            back = afc_read_bytes(afc, path) or b""
            for line in public_lines:
                if line.split()[1].encode("ascii") not in back:
                    raise DevError("verification failed: a key is missing from %s after writing" % path)
            what = "created" if old is None else "updated"
            report.append("%s: %s, %d key(s) added" % (path, what, len(added)))
        else:
            report.append("%s: already has the keys" % path)
    return report


def ssh_options(legacy):
    """-o options for one login. The legacy list is appended for the RSA/old-OpenSSH path."""
    known = os.path.join(ssh_dir(), KNOWN_HOSTS_NAME).replace("\\", "/")
    opts = ["StrictHostKeyChecking=accept-new", "HostKeyAlias=" + HOST_ALIAS,
            'UserKnownHostsFile="%s"' % known, "BatchMode=yes"]
    return opts + (LEGACY_SSH_OPTS if legacy else [])


def ssh_argv(port, key, legacy):
    argv = [find_exe("ssh"), "-i", key, "-p", str(port)]
    for opt in ssh_options(legacy):
        argv += ["-o", opt]
    return argv + ["%s@127.0.0.1" % SSH_USER]


def ssh_display(port, key, legacy):
    """The same ssh command as ssh_argv(), written for a PowerShell prompt."""
    words = ["ssh", "-i", '"%s"' % key, "-p", str(port)]
    for opt in ssh_options(legacy):
        words += ["-o", "'%s'" % opt if '"' in opt else opt]
    return " ".join(words + ["%s@127.0.0.1" % SSH_USER])


class SshSession:
    """Logs in to the phone through a Tunnel. Picks the key once: ed25519 first, then RSA with legacy options."""

    def __init__(self, port):
        self.port = port
        self.key = None
        self.legacy = False

    def connect(self):
        os.makedirs(ssh_dir(), exist_ok=True)
        problems = []
        for name, legacy in ((ED25519_NAME, False), (RSA_NAME, True)):
            key = os.path.join(ssh_dir(), name)
            if not os.path.exists(key):
                problems.append("%s is missing (run ssh-setup)" % name)
                continue
            try:
                probe = subprocess.run(ssh_argv(self.port, key, legacy) + ["true"], stdin=subprocess.DEVNULL,
                                       stdout=subprocess.DEVNULL, stderr=subprocess.PIPE,
                                       encoding="utf-8", errors="replace", timeout=120)
            except subprocess.TimeoutExpired:
                problems.append("%s: timed out" % name)
                continue
            if probe.returncode == 0:
                self.key, self.legacy = key, legacy
                if legacy:
                    print("ssh: the phone did not accept the ed25519 key; using %s with legacy options" % name,
                          file=sys.stderr)
                return self
            lines = probe.stderr.strip().splitlines()
            problems.append("%s: %s" % (name, lines[-1] if lines else "exit %d" % probe.returncode))
        raise DevError("cannot log in to the phone over SSH (%s). Is OpenSSH running on the phone, "
                       "and has ssh-setup been run?" % "; ".join(problems))

    def argv(self):
        return ssh_argv(self.port, self.key, self.legacy)


def ssh_run(session, remote=None, script=None, capture=False):
    """Run one remote command, or a shell script (fed to `sh -s` on stdin), or an interactive shell.

    Returns (exit code, captured stdout). Without capture the output goes straight to the console.
    """
    argv = session.argv()
    data = None
    if script is not None:
        argv.append("sh -s")
        data = script.encode("utf-8")
    elif remote is not None:
        argv.append(remote)
    result = subprocess.run(argv, input=data, stdout=subprocess.PIPE if capture else None)
    out = result.stdout.decode("utf-8", "replace") if capture else ""
    return result.returncode, out


# ---------------------------------------------------------------- deploy / launch / data helpers

def resolve_app_dir(source, tmp):
    """A local *.app directory: the directory itself, or the single Payload/*.app of an IPA extracted into tmp."""
    if os.path.isdir(source):
        app = source
    elif os.path.isfile(source) and zipfile.is_zipfile(source):
        with zipfile.ZipFile(source) as z:
            names = z.namelist()
            apps = sorted({n.split("/")[1] for n in names
                           if n.startswith("Payload/") and n.count("/") >= 2 and n.split("/")[1].endswith(".app")})
            if len(apps) != 1:
                raise DevError("%s: expected exactly one Payload/*.app, found %d" % (source, len(apps)))
            prefix = "Payload/%s/" % apps[0]
            for n in names:
                if n.startswith(prefix) and not n.endswith("/"):
                    z.extract(n, tmp)  # zipfile drops '..' and absolute parts of names
        app = os.path.join(tmp, "Payload", apps[0])
    else:
        raise DevError("%s is neither an .ipa nor an .app directory" % source)
    if not os.path.basename(os.path.normpath(app)).endswith(".app"):
        raise DevError("%s is not an .app bundle" % source)
    return app


def read_app_info(app_dir):
    path = os.path.join(app_dir, "Info.plist")
    if not os.path.isfile(path):
        raise DevError("%s has no Info.plist" % app_dir)
    with open(path, "rb") as f:
        return plistlib.load(f)


def deploy_script(name, exe):
    """Remote steps for deploy, run by `sh -s` as root. The old bundle is moved aside until the new one is in place."""
    app = "%s/%s.app" % (APPS_DIR, name)
    return (
        "APP=%(app)s\n"
        "NEW=%(new)s\n"
        "OLD=%(old)s\n"
        "EXE=%(exe)s\n"
        'killall "$EXE" 2>/dev/null || true\n'
        'rm -rf "$OLD"\n'
        'if [ -d "$APP" ] && ! mv "$APP" "$OLD"; then echo "deploy: cannot move the old app aside" >&2; exit 1; fi\n'
        'if mv "$NEW" "$APP"; then\n'
        '  chown -R root:wheel "$APP" || echo "deploy: warning: chown failed" >&2\n'
        '  chmod -R a+rX "$APP" || echo "deploy: warning: chmod failed" >&2\n'
        '  chmod 755 "$APP/$EXE" || echo "deploy: warning: chmod of the executable failed" >&2\n'
        '  rm -rf "$OLD"\n'
        '  echo "deploy: installed $APP"\n'
        "else\n"
        '  [ -d "$OLD" ] && mv "$OLD" "$APP"\n'
        '  echo "deploy: could not move the new bundle into place; the previous version was restored" >&2\n'
        "  exit 1\n"
        "fi\n"
        'if su mobile -c uicache; then echo "deploy: uicache ok"\n'
        'elif uicache; then echo "deploy: uicache ok (as root)"\n'
        'else echo "deploy: uicache failed" >&2; fi\n'
    ) % {"app": shlex.quote(app), "new": shlex.quote(app + ".new"),
         "old": shlex.quote(app + ".old"), "exe": shlex.quote(exe)}


LAUNCH_SCRIPT = 'if command -v open >/dev/null 2>&1; then open %s; else echo PODTUBE_NO_OPEN; fi\n'


def checked_bundle_id(bundle_id):
    if not BUNDLE_RE.fullmatch(bundle_id):
        raise DevError("not a bundle id: %r" % bundle_id)
    return bundle_id


def data_remote(bundle_id, rel, base=DATA_ROOT):
    """<base>/<bundle-id>/<rel>. rel must stay inside the app's own folder."""
    norm = posixpath.normpath(rel.replace("\\", "/"))
    if norm in ("", ".") or norm.startswith("/") or norm == ".." or norm.startswith("../"):
        raise DevError("remote path must be relative and stay inside the app data folder: %r" % rel)
    return "%s/%s/%s" % (base, checked_bundle_id(bundle_id), norm)


def put_data_file(afc, bundle_id, local, rel, base=DATA_ROOT):
    remote = data_remote(bundle_id, rel, base)
    ensure_dir(afc, posixpath.dirname(remote))
    sent = afc_push(afc, local, remote)
    got = file_size(afc.stat(remote) or {})
    if got != sent:
        raise DevError("size mismatch after upload: sent %d bytes, device has %d" % (sent, got))
    return remote, sent


def get_data_file(afc, bundle_id, rel, local, base=DATA_ROOT):
    remote = data_remote(bundle_id, rel, base)
    info = afc.stat(remote)
    if info is None:
        raise DevError("%s: no such file" % remote)
    if is_dir(info):
        raise DevError("%s is a directory" % remote)
    if os.path.isdir(local):
        local = os.path.join(local, posixpath.basename(remote))
    got = afc_pull(afc, remote, local, file_size(info))
    return remote, local, got


# ---------------------------------------------------------------- commands: tunnel, SSH, deploy, data

def cmd_tunnel(dev, args):
    tun = Tunnel(dev.device_id, args.local_port, args.remote_port)
    if not device_port_open(dev, args.remote_port):
        print("warning: nothing is listening on device port %d yet; connections will fail until OpenSSH runs"
              % args.remote_port, file=sys.stderr)
    print("tunnel 127.0.0.1:%d -> device port %d (Ctrl+C to stop)" % (tun.port, args.remote_port), flush=True)
    try:
        tun.serve()
    except KeyboardInterrupt:
        pass
    finally:
        tun.close()
    print("tunnel stopped")
    return 0


def cmd_ssh_setup(dev, args):
    check_afc2(dev, "ssh-setup")
    keys = ensure_ssh_keys()
    with open_afc2(dev, "ssh-setup") as afc:
        for line in install_authorized_keys(afc, [keys["ed25519"][1], keys["rsa"][1]]):
            print(line)
    print("keys: %s (tried first), %s (RSA fallback)" % (keys["ed25519"][0], keys["rsa"][0]))
    print("\nTo log in by hand, start the tunnel in another window, then run ssh:")
    print("  python -I tools\\dev.py tunnel --local-port 2222")
    print("  " + ssh_display(2222, keys["ed25519"][0], False) + "        (ed25519)")
    print("  " + ssh_display(2222, keys["rsa"][0], True) + "        (RSA, old OpenSSH)")
    print("or let the tool run commands for you:  python -I tools\\dev.py sh uname -a")
    return 0


def remote_command(words):
    """ssh-style: the words joined with spaces, after an optional leading '--'. None means an interactive shell."""
    if words[:1] == ["--"]:
        words = words[1:]
    return " ".join(words) if words else None


def cmd_sh(dev, args):
    if not device_port_open(dev, SSH_PORT):
        raise DevError(NO_SSHD)
    remote = remote_command(args.remote_words)
    with tunnel_to_device(dev) as tun:
        session = SshSession(tun.port).connect()
        rc, _out = ssh_run(session, remote=remote)
    return rc


def cmd_launch(dev, args):
    bundle_id = checked_bundle_id(args.bundle_id)
    if not device_port_open(dev, SSH_PORT):
        raise DevError(NO_SSHD)
    with tunnel_to_device(dev) as tun:
        session = SshSession(tun.port).connect()
        rc, out = ssh_run(session, script=LAUNCH_SCRIPT % shlex.quote(bundle_id), capture=True)
    if "PODTUBE_NO_OPEN" in out:
        print("The 'open' command is not on the phone (Cydia package com.conradkramer.open).\n"
              "Tap the icon of %s on the phone instead." % bundle_id)
        return 0
    sys.stdout.write(out)
    return rc


def cmd_deploy(dev, args):
    started = time.monotonic()
    source = os.path.abspath(args.source)
    check_afc2(dev, "deploy")
    if not device_port_open(dev, SSH_PORT):
        raise DevError(NO_SSHD)
    with tempfile.TemporaryDirectory(prefix="podtube-deploy-") as tmp:
        app_dir = resolve_app_dir(source, tmp)
        name = os.path.basename(os.path.normpath(app_dir))[:-len(".app")]
        exe = read_app_info(app_dir).get("CFBundleExecutable")
        if not exe or not os.path.isfile(os.path.join(app_dir, exe)):
            raise DevError("%s: CFBundleExecutable %r is missing from the bundle" % (app_dir, exe))
        remote_new = "%s/%s.app.new" % (APPS_DIR, name)
        with tunnel_to_device(dev) as tun:
            session = SshSession(tun.port).connect()
            t0 = time.monotonic()
            with open_afc2(dev, "deploy") as afc:
                afc_rmtree(afc, remote_new)
                files, nbytes = afc_upload_tree(afc, app_dir, remote_new)
            t1 = time.monotonic()
            print("uploaded %d files (%.1f MB) to %s in %.1f s" % (files, nbytes / 1e6, remote_new, t1 - t0))
            rc, _out = ssh_run(session, script=deploy_script(name, exe))
            print("remote steps took %.1f s" % (time.monotonic() - t1))
    print("deploy total: %.1f s" % (time.monotonic() - started))
    if rc != 0:
        raise DevError("remote steps exited with %d; the new bundle is still in %s" % (rc, remote_new))
    return 0


def cmd_dataput(dev, args):
    if not os.path.isfile(args.local):
        raise DevError("not a file: %s" % args.local)
    with open_afc2(dev, "dataput") as afc:
        remote, sent = put_data_file(afc, args.bundle_id, args.local, args.remote_rel)
    print("put %d bytes -> %s" % (sent, remote))
    return 0


def cmd_dataget(dev, args):
    with open_afc2(dev, "dataget") as afc:
        remote, local, got = get_data_file(afc, args.bundle_id, args.remote_rel, args.local)
    print("got %d bytes from %s -> %s" % (got, remote, local))
    return 0


# ---------------------------------------------------------------- CLI

def build_parser():
    udid = argparse.ArgumentParser(add_help=False)
    udid.add_argument("--udid", metavar="UDID", help="device to use when several are attached")
    afc2 = argparse.ArgumentParser(add_help=False)
    afc2.add_argument("--afc2", action="store_true",
                      help="use com.apple.afc2 (whole filesystem; jailbroken devices only)")

    parser = argparse.ArgumentParser(description="PodTube iPhone 3G device tool (usbmux via Apple Mobile Device Service).")
    sub = parser.add_subparsers(dest="command", metavar="COMMAND", required=True)

    def add(name, help_text, func, *extra):
        sp = sub.add_parser(name, help=help_text, description=help_text, parents=[udid, *extra])
        sp.set_defaults(func=func)
        return sp

    add("info", "device name, versions, UDID, free disk, jailbreak services, Cydia", cmd_info)
    sp = add("apps", "list installed apps (User by default)", cmd_apps)
    sp.add_argument("--all", action="store_true", help="include System apps")
    sp = add("ls", "list a directory on the device", cmd_ls, afc2)
    sp.add_argument("path")
    sp = add("push", "copy a local file to the device", cmd_push, afc2)
    sp.add_argument("local")
    sp.add_argument("remote")
    sp = add("pull", "copy a device file to the PC", cmd_pull, afc2)
    sp.add_argument("remote")
    sp.add_argument("local")
    sp = add("rm", "delete a file or an empty directory on the device", cmd_rm, afc2)
    sp.add_argument("remote")
    sp = add("install", "upload an .ipa to /PublicStaging and install it (Developer type)", cmd_install)
    sp.add_argument("ipa")
    sp = add("uninstall", "uninstall an app by bundle id", cmd_uninstall)
    sp.add_argument("bundle_id")
    sp = add("syslog", "stream com.apple.syslog_relay", cmd_syslog)
    sp.add_argument("--grep", metavar="REGEX", help="only show lines matching REGEX")
    sp.add_argument("--seconds", type=float, metavar="N", help="stop after N seconds (default: until Ctrl+C)")
    sp = add("crashes", "list crash reports; --pull copies them to a folder", cmd_crashes)
    sp.add_argument("--pull", metavar="DIR", help="copy the (matching) reports into DIR")
    sp.add_argument("--grep", metavar="REGEX", help="only reports whose device path matches REGEX")
    sp = add("tunnel", "forward 127.0.0.1:<local-port> to a device port over usbmux (like iproxy); Ctrl+C stops it",
             cmd_tunnel)
    sp.add_argument("--local-port", type=int, default=2222, metavar="PORT")
    sp.add_argument("--remote-port", type=int, default=SSH_PORT, metavar="PORT")
    add("ssh-setup", "install the SSH keys on the phone (needs AFC2) and print the ssh command", cmd_ssh_setup)
    sp = add("sh", "run a command on the phone over SSH as root (no command: interactive shell)", cmd_sh)
    sp.add_argument("remote_words", nargs=argparse.REMAINDER, metavar="command ...",
                    help="remote command; the words are joined with spaces, as with ssh")
    sp = add("deploy", "upload an .app (or the .app inside an .ipa) over AFC2, then install it over SSH", cmd_deploy)
    sp.add_argument("source", metavar="FILE.ipa|App.app")
    sp = add("launch", "launch an app by bundle id over SSH (uses 'open' if the phone has it)", cmd_launch)
    sp.add_argument("bundle_id")
    sp = add("dataput", "copy a local file into /var/mobile/Library/<bundle-id>/ (AFC2)", cmd_dataput)
    sp.add_argument("bundle_id")
    sp.add_argument("local")
    sp.add_argument("remote_rel", metavar="REMOTE_REL")
    sp = add("dataget", "copy a file out of /var/mobile/Library/<bundle-id>/ (AFC2)", cmd_dataget)
    sp.add_argument("bundle_id")
    sp.add_argument("remote_rel", metavar="REMOTE_REL")
    sp.add_argument("local")
    return parser


def main(argv=None):
    # Device names and app names are UTF-8; do not depend on the console code page.
    sys.stdout.reconfigure(encoding="utf-8", errors="replace")
    sys.stderr.reconfigure(encoding="utf-8", errors="replace")
    args = build_parser().parse_args(argv)
    try:
        with Device(args.udid) as dev:
            return args.func(dev, args)
    except DevError as e:
        print("error: %s" % e, file=sys.stderr)
    except KeyboardInterrupt:
        print("interrupted", file=sys.stderr)
        return 130
    except (OSError, ValueError) as e:
        # OSError: socket/SSL failures and timeouts. ValueError: malformed plist replies.
        print("error: %s" % (str(e) or type(e).__name__), file=sys.stderr)
    return 1


if __name__ == "__main__":
    sys.exit(main())
