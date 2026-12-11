#!/usr/bin/env python3
"""Mach-O inspection and release gates for the iPhone 3G build (armv6, iOS 4.2).

Standard library only. Used by iphone3g/Makefile and .github/workflows/iphone3g.yml.

  archs [--require ARCH] FILE...
      List the architectures of thin or fat files. With --require, exit 1 when a
      file lacks that architecture (e.g. --require armv6 for the SDK check).

  dump FILE
      Describe every slice of FILE: header, load commands, dylibs, imports and
      code signature. Prints only; no gates.

  report --binary B --tools DIR --ld LD --ldid LDID --clang CLANG --out REPORT
      Run the cctools-port tools (otool, nm, lipo) and ldid on B, parse B with
      this module, write REPORT, print it, and exit 1 if any gate fails.

The gates encode what iOS 4.2.1 (armv6, dyld from iOS 4) can load:
  * single thin ARMv6 MH_EXECUTE, LC_VERSION_MIN_IPHONEOS 4.2.0, no PIE;
  * LC_UNIXTHREAD entry (crt1.3.1.o), no LC_MAIN, no LC_BUILD_VERSION,
    no LC_DYLD_CHAINED_FIXUPS / LC_DYLD_EXPORTS_TRIE, no __DATA_CONST;
  * no imports of the iOS 5+/6+ Objective-C ARC/runtime entry points;
  * integer division helpers bound to libgcc_s.1.dylib;
  * code signature with exactly one CodeDirectory, hashType SHA-1 (1).
"""

import argparse
import datetime
import hashlib
import os
import struct
import subprocess
import sys

FAT_MAGIC = 0xCAFEBABE
FAT_MAGIC_64 = 0xCAFEBABF
MH_MAGIC = 0xFEEDFACE
SUPERBLOB_MAGIC = 0xFADE0CC0
CODEDIR_MAGIC = 0xFADE0C02
MH_EXECUTE = 0x2
MH_PIE = 0x200000
FILETYPES = {1: "OBJECT", 2: "EXECUTE", 3: "FVMLIB", 4: "CORE", 5: "PRELOAD", 6: "DYLIB", 7: "DYLINKER", 8: "BUNDLE"}

CPU_TYPE_ARM = 12
CPU_SUBTYPE_ARM_V6 = 6
ARM_SUBTYPES = {5: "v4t", 6: "v6", 7: "v5tej", 8: "xscale", 9: "v7", 10: "v7f",
                11: "v7s", 12: "v7k", 13: "v8", 14: "v6m", 15: "v7m", 16: "v7em"}

HASH_TYPES = {1: "sha1", 2: "sha256", 3: "sha256-truncated", 4: "sha384"}

LC_REQ_DYLD = 0x80000000
LC_SEGMENT = 0x01
LC_SYMTAB = 0x02
LC_UNIXTHREAD = 0x05
LC_DYSYMTAB = 0x0B
LC_LOAD_DYLIB = 0x0C
LC_LOAD_WEAK_DYLIB = 0x18 | LC_REQ_DYLD
LC_RPATH = 0x1C | LC_REQ_DYLD
LC_CODE_SIGNATURE = 0x1D
LC_REEXPORT_DYLIB = 0x1F | LC_REQ_DYLD
LC_LAZY_LOAD_DYLIB = 0x20
LC_LOAD_UPWARD_DYLIB = 0x23 | LC_REQ_DYLD
LC_VERSION_MIN_MACOSX = 0x24
LC_VERSION_MIN_IPHONEOS = 0x25
LC_MAIN = 0x28 | LC_REQ_DYLD
LC_BUILD_VERSION = 0x32
LC_DYLD_EXPORTS_TRIE = 0x33 | LC_REQ_DYLD
LC_DYLD_CHAINED_FIXUPS = 0x34 | LC_REQ_DYLD
DEPENDENT_DYLIB_CMDS = (LC_LOAD_DYLIB, LC_LOAD_WEAK_DYLIB, LC_REEXPORT_DYLIB,
                        LC_LOAD_UPWARD_DYLIB, LC_LAZY_LOAD_DYLIB)

LC_NAMES = {
    0x01: "LC_SEGMENT", 0x02: "LC_SYMTAB", 0x03: "LC_SYMSEG", 0x04: "LC_THREAD",
    0x05: "LC_UNIXTHREAD", 0x06: "LC_LOADFVMLIB", 0x07: "LC_IDFVMLIB", 0x08: "LC_IDENT",
    0x09: "LC_FVMFILE", 0x0A: "LC_PREPAGE", 0x0B: "LC_DYSYMTAB", 0x0C: "LC_LOAD_DYLIB",
    0x0D: "LC_ID_DYLIB", 0x0E: "LC_LOAD_DYLINKER", 0x0F: "LC_ID_DYLINKER",
    0x10: "LC_PREBOUND_DYLIB", 0x11: "LC_ROUTINES", 0x12: "LC_SUB_FRAMEWORK",
    0x13: "LC_SUB_UMBRELLA", 0x14: "LC_SUB_CLIENT", 0x15: "LC_SUB_LIBRARY",
    0x16: "LC_TWOLEVEL_HINTS", 0x17: "LC_PREBIND_CKSUM", 0x18: "LC_LOAD_WEAK_DYLIB",
    0x19: "LC_SEGMENT_64", 0x1A: "LC_ROUTINES_64", 0x1B: "LC_UUID", 0x1C: "LC_RPATH",
    0x1D: "LC_CODE_SIGNATURE", 0x1E: "LC_SEGMENT_SPLIT_INFO", 0x1F: "LC_REEXPORT_DYLIB",
    0x20: "LC_LAZY_LOAD_DYLIB", 0x21: "LC_ENCRYPTION_INFO", 0x22: "LC_DYLD_INFO",
    0x23: "LC_LOAD_UPWARD_DYLIB", 0x24: "LC_VERSION_MIN_MACOSX",
    0x25: "LC_VERSION_MIN_IPHONEOS", 0x26: "LC_FUNCTION_STARTS", 0x27: "LC_DYLD_ENVIRONMENT",
    0x28: "LC_MAIN", 0x29: "LC_DATA_IN_CODE", 0x2A: "LC_SOURCE_VERSION",
    0x2B: "LC_DYLIB_CODE_SIGN_DRS", 0x2C: "LC_ENCRYPTION_INFO_64", 0x2D: "LC_LINKER_OPTION",
    0x2E: "LC_LINKER_OPTIMIZATION_HINT", 0x2F: "LC_VERSION_MIN_TVOS",
    0x30: "LC_VERSION_MIN_WATCHOS", 0x31: "LC_NOTE", 0x32: "LC_BUILD_VERSION",
    0x33: "LC_DYLD_EXPORTS_TRIE", 0x34: "LC_DYLD_CHAINED_FIXUPS", 0x35: "LC_FILESET_ENTRY",
}

# Objective-C runtime / ARC entry points that iOS 4 libobjc does not provide.
FORBIDDEN_EXACT = (
    "_objc_autoreleasePoolPush", "_objc_autoreleasePoolPop", "_objc_retain", "_objc_release",
    "_objc_autorelease", "_objc_storeStrong", "_objc_retainAutoreleasedReturnValue",
    "_objc_autoreleaseReturnValue", "_objc_storeWeak", "_objc_alloc", "_objc_alloc_init",
    "___isPlatformVersionAtLeast", "___isOSVersionAtLeast",
)
FORBIDDEN_PREFIX = (
    "_objc_loadWeak", "_objc_setProperty_nonatomic", "_objc_setProperty_atomic",
    "_objc_opt_", "_objc_msgSend$",
)
# armv6 has no integer divide: clang calls these from libgcc (libgcc_s.1.dylib on iOS).
DIVISION_HELPERS = ("___udivsi3", "___divsi3", "___modsi3", "___umodsi3",
                    "___udivdi3", "___divdi3", "___umoddi3", "___moddi3")

CCTOOLS_PREFIX = "arm-apple-darwin11-"


def cstr(buf, off):
    """NUL-terminated string at buf[off:]."""
    if off < 0 or off >= len(buf):
        return ""
    end = buf.find(b"\0", off)
    if end < 0:
        end = len(buf)
    return buf[off:end].decode("utf-8", "replace")


def arch_name(cputype, cpusubtype):
    if cputype == CPU_TYPE_ARM:
        return "arm" + ARM_SUBTYPES.get(cpusubtype & 0xFF, "?%d" % cpusubtype)
    return "cpu%d/%d" % (cputype, cpusubtype & 0xFFFFFF)


def slices(data):
    """[(cputype, cpusubtype, bytes)] for a thin or fat 32-bit Mach-O file."""
    if len(data) >= 8 and struct.unpack(">I", data[:4])[0] == FAT_MAGIC:
        nfat = struct.unpack(">I", data[4:8])[0]
        out = []
        for i in range(nfat):
            cpu, sub, off, size, _align = struct.unpack(">5I", data[8 + 20 * i:28 + 20 * i])
            out.append((cpu, sub, data[off:off + size]))
        return out
    if len(data) >= 8 and struct.unpack(">I", data[:4])[0] == FAT_MAGIC_64:
        raise ValueError("64-bit fat files are not supported")
    if len(data) < 28:
        raise ValueError("file too small to be a Mach-O")
    if struct.unpack("<I", data[:4])[0] == MH_MAGIC:
        cpu, sub = struct.unpack("<2I", data[4:12])
    elif struct.unpack(">I", data[:4])[0] == MH_MAGIC:
        cpu, sub = struct.unpack(">2I", data[4:12])
    else:
        raise ValueError("not a 32-bit Mach-O file (magic %s)" % data[:4].hex())
    return [(cpu, sub, data)]


def parse_superblob(data, off, size):
    """Code signature SuperBlob (always big-endian)."""
    blob = data[off:off + size]
    if len(blob) < 12:
        raise ValueError("code signature is truncated")
    magic, length, count = struct.unpack(">3I", blob[:12])
    if magic != SUPERBLOB_MAGIC:
        raise ValueError("code signature has magic %08x" % magic)
    slots = []
    for i in range(count):
        slot_type, slot_off = struct.unpack(">2I", blob[12 + 8 * i:20 + 8 * i])
        slots.append((slot_type, slot_off))
    codedirs = []
    for slot_type, slot_off in slots:
        # 0 = CodeDirectory; 0x1000.. = alternate CodeDirectories (other hash types)
        if slot_type != 0 and not (0x1000 <= slot_type < 0x2000):
            continue
        cd = blob[slot_off:]
        if len(cd) < 44 or struct.unpack(">I", cd[:4])[0] != CODEDIR_MAGIC:
            codedirs.append({"slot": slot_type, "error": "bad CodeDirectory magic"})
            continue
        version, flags, _hash_off, ident_off, nspecial, ncode, code_limit = struct.unpack(">7I", cd[8:36])
        hash_size, hash_type, platform, page_size = struct.unpack(">4B", cd[36:40])
        codedirs.append({
            "slot": slot_type, "version": version, "flags": flags, "hash_type": hash_type,
            "hash_name": HASH_TYPES.get(hash_type, "?%d" % hash_type), "hash_size": hash_size,
            "platform": platform, "page_size": 1 << page_size if page_size < 32 else 0,
            "code_slots": ncode, "special_slots": nspecial, "code_limit": code_limit,
            "ident": cstr(cd, ident_off),
        })
    return {"length": length, "slots": slots, "codedirs": codedirs}


class MachO:
    """One thin 32-bit Mach-O slice."""

    def __init__(self, data):
        if struct.unpack("<I", data[:4])[0] == MH_MAGIC:
            self.e = "<"
        elif struct.unpack(">I", data[:4])[0] == MH_MAGIC:
            self.e = ">"
        else:
            raise ValueError("not a thin 32-bit Mach-O slice")
        self.data = data
        (self.magic, self.cputype, self.cpusubtype, self.filetype, self.ncmds,
         self.sizeofcmds, self.flags) = self.unpack("7I", 0)
        self.cmds = []  # (cmd, cmdsize, offset)
        off = 28
        for _ in range(self.ncmds):
            cmd, size = self.unpack("2I", off)
            if size < 8 or off + size > len(data):
                raise ValueError("load command at 0x%x runs past the end of the file" % off)
            self.cmds.append((cmd, size, off))
            off += size
        if off - 28 != self.sizeofcmds:
            raise ValueError("sizeofcmds is %d but load commands take %d bytes" % (self.sizeofcmds, off - 28))

    def unpack(self, fmt, off):
        size = struct.calcsize(self.e + fmt)
        if off + size > len(self.data):
            raise ValueError("read past the end of the file at 0x%x" % off)
        return struct.unpack(self.e + fmt, self.data[off:off + size])

    def find(self, cmd_value):
        return [(size, off) for cmd, size, off in self.cmds if cmd == cmd_value]

    def segments(self):
        """[(segname, vmaddr, vmsize, [(sectname, segname), ...])]"""
        out = []
        for cmd, size, off in self.cmds:
            if cmd != LC_SEGMENT:
                continue
            segname = cstr(self.data[off + 8:off + 24], 0)
            vmaddr, vmsize = self.unpack("2I", off + 24)
            nsects = self.unpack("I", off + 48)[0]
            sects = []
            for i in range(nsects):
                so = off + 56 + 68 * i
                sects.append((cstr(self.data[so:so + 16], 0), cstr(self.data[so + 16:so + 32], 0)))
            out.append((segname, vmaddr, vmsize, sects))
        return out

    def dependents(self):
        """[(cmd, path)] for every dylib dependency; ordinal N is entry N-1."""
        out = []
        for cmd, size, off in self.cmds:
            if cmd in DEPENDENT_DYLIB_CMDS:
                out.append((cmd, cstr(self.data[off:off + size], self.unpack("I", off + 8)[0])))
        return out

    def rpaths(self):
        return [cstr(self.data[off:off + size], self.unpack("I", off + 8)[0])
                for size, off in self.find(LC_RPATH)]

    def undefined_symbols(self):
        """[(name, library_ordinal)] for the undefined (imported) symbols."""
        hits = self.find(LC_SYMTAB)
        dyhits = self.find(LC_DYSYMTAB)
        if not hits or not dyhits:
            return []
        symoff, _nsyms, stroff, strsize = self.unpack("4I", hits[0][1] + 8)
        dy = self.unpack("18I", dyhits[0][1] + 8)
        iundef, nundef = dy[4], dy[5]
        strtab = self.data[stroff:stroff + strsize]
        out = []
        for i in range(iundef, iundef + nundef):
            strx, _ntype, _nsect, ndesc, _nvalue = self.unpack("IBBHI", symoff + 12 * i)
            out.append((cstr(strtab, strx), (ndesc >> 8) & 0xFF))
        return out

    def ordinal_name(self, ordinal, deps):
        if ordinal == 0:
            return "(self)"
        if ordinal == 0xFE:
            return "(dynamic_lookup)"
        if ordinal == 0xFF:
            return "(executable)"
        if 1 <= ordinal <= len(deps):
            return deps[ordinal - 1][1]
        return "(ordinal %d)" % ordinal

    def unixthread(self):
        hits = self.find(LC_UNIXTHREAD)
        if not hits:
            return None
        off = hits[0][1]
        flavor, count = self.unpack("2I", off + 8)
        n = min(count, 17)
        regs = self.unpack("%dI" % n, off + 16) if n > 0 else ()
        pc = regs[15] if len(regs) > 15 else None
        return {"flavor": flavor, "count": count, "pc": pc}

    def version_min(self, cmd_value):
        hits = self.find(cmd_value)
        if len(hits) != 1:
            return None
        return self.unpack("2I", hits[0][1] + 8)  # (version, sdk)

    def codesign(self):
        hits = self.find(LC_CODE_SIGNATURE)
        if not hits:
            return None
        dataoff, datasize = self.unpack("2I", hits[0][1] + 8)
        return parse_superblob(self.data, dataoff, datasize)


def fmt_version(v):
    return "%d.%d.%d" % ((v >> 16) & 0xFFFF, (v >> 8) & 0xFF, v & 0xFF)


def lc_name(cmd):
    base = cmd & ~LC_REQ_DYLD
    name = LC_NAMES.get(base, "LC_UNKNOWN")
    return "%s (0x%x)" % (name, cmd)


def describe(m, label):
    """Human-readable dump of one slice (no gates)."""
    lines = []
    lines.append("--- %s ---" % label)
    lines.append("header: magic=0x%08x cputype=%d cpusubtype=%d (%s) filetype=%d (%s) ncmds=%d sizeofcmds=%d flags=0x%x"
                 % (m.magic, m.cputype, m.cpusubtype, arch_name(m.cputype, m.cpusubtype),
                    m.filetype, FILETYPES.get(m.filetype, "?"), m.ncmds, m.sizeofcmds, m.flags))
    lines.append("load commands:")
    for cmd, size, off in m.cmds:
        extra = ""
        if cmd == LC_SEGMENT:
            segname = cstr(m.data[off + 8:off + 24], 0)
            vmaddr, vmsize = m.unpack("2I", off + 24)
            extra = " %s vmaddr=0x%x vmsize=0x%x" % (segname, vmaddr, vmsize)
        elif cmd in DEPENDENT_DYLIB_CMDS or cmd == LC_RPATH:
            extra = " " + cstr(m.data[off:off + size], m.unpack("I", off + 8)[0])
        elif cmd == LC_VERSION_MIN_IPHONEOS:
            v, sdk = m.unpack("2I", off + 8)
            extra = " version=%s sdk=%s" % (fmt_version(v), fmt_version(sdk))
        elif cmd == LC_UNIXTHREAD:
            ut = m.unixthread()
            extra = " pc=0x%x" % ut["pc"] if ut and ut["pc"] is not None else ""
        elif cmd == LC_CODE_SIGNATURE:
            doff, dsize = m.unpack("2I", off + 8)
            extra = " dataoff=0x%x datasize=%d" % (doff, dsize)
        lines.append("  %s size=%d%s" % (lc_name(cmd), size, extra))
    lines.append("dependent dylibs (ordinal order):")
    for i, (cmd, path) in enumerate(m.dependents(), 1):
        lines.append("  %2d %s %s" % (i, lc_name(cmd).split(" (")[0], path))
    lines.append("sections:")
    for segname, vmaddr, vmsize, sects in m.segments():
        names = "  ".join("%s(%s)" % (s, g) for s, g in sects) or "-"
        lines.append("  %s: %s" % (segname, names))
    deps = m.dependents()
    undef = m.undefined_symbols()
    lines.append("undefined symbols (%d):" % len(undef))
    for name, ordinal in sorted(undef):
        lines.append("  %-48s <- %s" % (name, m.ordinal_name(ordinal, deps)))
    sig = m.codesign()
    if sig is None:
        lines.append("code signature: none")
    else:
        lines.append("code signature: superblob length=%d slots=%s" % (
            sig["length"], ", ".join("0x%x" % t for t, _ in sig["slots"]) or "-"))
        for cd in sig["codedirs"]:
            if "error" in cd:
                lines.append("  slot 0x%x: %s" % (cd["slot"], cd["error"]))
            else:
                lines.append("  slot 0x%x: CodeDirectory v=0x%x hashType=%d (%s) hashSize=%d "
                             "codeSlots=%d specialSlots=%d ident=%s" % (
                                 cd["slot"], cd["version"], cd["hash_type"], cd["hash_name"],
                                 cd["hash_size"], cd["code_slots"], cd["special_slots"], cd["ident"]))
    return lines


def gates_for(m, data_slices):
    """Return [(name, ok, detail)] for a thin armv6 iOS 4.2 executable."""
    out = []

    def gate(name, ok, detail=""):
        out.append((name, bool(ok), detail))

    gate("single architecture (thin file)", len(data_slices) == 1,
         "slices=%d" % len(data_slices))
    gate("architecture is armv6 (cputype 12, cpusubtype 6)",
         m.cputype == CPU_TYPE_ARM and (m.cpusubtype & 0xFF) == CPU_SUBTYPE_ARM_V6,
         "cputype=%d cpusubtype=%d" % (m.cputype, m.cpusubtype))
    gate("file type is MH_EXECUTE", m.filetype == MH_EXECUTE,
         FILETYPES.get(m.filetype, "?"))
    gate("not position independent (no MH_PIE; iOS 4.2 has no ASLR)", not (m.flags & MH_PIE),
         "flags=0x%x" % m.flags)

    vmin = m.find(LC_VERSION_MIN_IPHONEOS)
    vm = m.version_min(LC_VERSION_MIN_IPHONEOS)
    gate("exactly one LC_VERSION_MIN_IPHONEOS, version 4.2.0",
         vm is not None and fmt_version(vm[0]) == "4.2.0",
         "count=%d version=%s" % (len(vmin), fmt_version(vm[0]) if vm else "-"))
    gate("no LC_VERSION_MIN_MACOSX", not m.find(LC_VERSION_MIN_MACOSX))
    gate("no LC_BUILD_VERSION (iOS 12+ only)", not m.find(LC_BUILD_VERSION))
    gate("no LC_MAIN (iOS < 6 needs LC_UNIXTHREAD)", not m.find(LC_MAIN))
    ut = m.unixthread()
    gate("LC_UNIXTHREAD present (entry from crt1.3.1.o)", ut is not None)
    text = [s for s in m.segments() if s[0] == "__TEXT"]
    pc = (ut or {}).get("pc")
    in_text = False
    if pc is not None and text:
        pc &= ~1
        in_text = any(vm_addr <= pc < vm_addr + vm_size for _, vm_addr, vm_size, _ in text)
    gate("entry PC lies inside __TEXT", in_text, "pc=%s" % ("0x%x" % pc if pc is not None else "-"))
    gate("no LC_DYLD_CHAINED_FIXUPS", not m.find(LC_DYLD_CHAINED_FIXUPS))
    gate("no LC_DYLD_EXPORTS_TRIE", not m.find(LC_DYLD_EXPORTS_TRIE))
    segs = [s[0] for s in m.segments()]
    gate("no __DATA_CONST segment", "__DATA_CONST" not in segs)
    methlist = [("%s,%s" % (s, g)) for _, _, _, sects in m.segments() for s, g in sects
                if s.startswith("__objc_methlist")]
    gate("no __objc_methlist (relative method lists) sections", not methlist, ", ".join(methlist))
    gate("no LC_RPATH", not m.rpaths(), ", ".join(m.rpaths()))

    deps = m.dependents()
    bad = [p for _, p in deps if not (p.startswith("/usr/lib/") or p.startswith("/System/Library/Frameworks/"))]
    gate("dylibs are iOS system paths (/usr/lib, /System/Library/Frameworks)", not bad,
         ", ".join(bad))

    sig = m.codesign()
    gate("LC_CODE_SIGNATURE present", sig is not None)

    undef = m.undefined_symbols()
    forbidden = sorted({n for n, _ in undef if n in FORBIDDEN_EXACT or n.startswith(FORBIDDEN_PREFIX)})
    gate("no forbidden iOS 5+/6+ runtime imports", not forbidden, ", ".join(forbidden))

    helpers = [(n, m.ordinal_name(o, deps)) for n, o in undef if n in DIVISION_HELPERS]
    helper_ok = all("libgcc_s" in lib for _, lib in helpers)
    gate("integer division helpers bind to libgcc_s", helper_ok,
         ", ".join("%s<-%s" % (n, lib) for n, lib in helpers) or "none referenced")

    dyn = [n for n, o in undef if o in (0, 0xFE)]
    gate("no import bound to self or dynamic_lookup", not dyn, ", ".join(dyn))

    cds = sig["codedirs"] if sig else []
    sha1_only = (len(cds) == 1 and cds[0].get("slot") == 0 and cds[0].get("hash_type") == 1)
    gate("code signature: one CodeDirectory, SHA-1 (hashType 1)", sha1_only,
         "; ".join("slot 0x%x hashType=%s" % (c.get("slot", -1), c.get("hash_type", "?")) for c in cds) or "none")
    return out


def run_tool(argv):
    try:
        p = subprocess.run(argv, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, check=False)
        return p.returncode, p.stdout.decode("utf-8", "replace")
    except OSError as e:
        return 127, "cannot run %s: %s" % (argv[0], e)


def sha256_file(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def cmd_archs(args):
    rc = 0
    for path in args.files:
        with open(path, "rb") as f:
            data = f.read()
        try:
            names = [arch_name(c, s) for c, s, _ in slices(data)]
        except ValueError as e:
            print("%s: ERROR %s" % (path, e))
            rc = 1
            continue
        print("%s: %s" % (path, " ".join(names)))
        if args.require and args.require not in names:
            print("ERROR: %s has no %s slice" % (path, args.require), file=sys.stderr)
            rc = 1
    return rc


def cmd_dump(args):
    with open(args.file, "rb") as f:
        data = f.read()
    for cpu, sub, sdata in slices(data):
        print("\n".join(describe(MachO(sdata), "%s slice %s" % (args.file, arch_name(cpu, sub)))))
    return 0


def cmd_report(args):
    with open(args.binary, "rb") as f:
        data = f.read()
    lines = []
    add = lines.append
    tools = args.tools
    results = []  # (name, ok, detail)

    add("PodTube 3G (iphone3g) binary report")
    add("generated (UTC): %s" % datetime.datetime.now(datetime.timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ"))
    add("binary: %s" % args.binary)
    add("binary size: %d bytes, sha256: %s" % (len(data), hashlib.sha256(data).hexdigest()))
    add("ldid: %s (sha256 %s)" % (args.ldid, sha256_file(args.ldid) if os.path.exists(args.ldid) else "missing"))
    add("sdk: %s" % (args.sdk_info or "(not recorded)"))
    rc, out = run_tool([args.clang, "--version"])
    add("clang: %s" % (out.splitlines()[0] if rc == 0 and out else "unavailable (%s)" % out.strip()))
    rc, out = run_tool([args.ld, "-v"])
    add("ld: %s" % (" | ".join(l for l in out.splitlines() if l.strip())[:400] if rc == 0 else "unavailable: %s" % out.strip()))
    add("")

    def section(title, argv, must_succeed=True):
        rc, out = run_tool(argv)
        add("== %s ==" % title)
        add(out.rstrip() if out.strip() else "(no output)")
        add("")
        if must_succeed:
            results.append(("tool ok: %s" % title, rc == 0, "exit %d" % rc))
        return out

    section("lipo -info", [os.path.join(tools, CCTOOLS_PREFIX + "lipo"), "-info", args.binary])
    section("otool -hv", [os.path.join(tools, CCTOOLS_PREFIX + "otool"), "-hv", args.binary])
    section("otool -l (load commands)", [os.path.join(tools, CCTOOLS_PREFIX + "otool"), "-l", args.binary])
    section("otool -L (dylibs)", [os.path.join(tools, CCTOOLS_PREFIX + "otool"), "-L", args.binary])
    section("nm -u (undefined symbols)", [os.path.join(tools, CCTOOLS_PREFIX + "nm"), "-u", args.binary])
    section("ldid -e (entitlements)", [args.ldid, "-e", args.binary])
    ldid_h = section("ldid -h (code directory hashes)", [args.ldid, "-h", args.binary])

    ldid_choices = [l.split("=", 1)[1] for l in ldid_h.splitlines() if l.startswith("Hash choices=")]
    results.append(("ldid -h: hash choices are sha1 only",
                    ldid_choices == ["sha1"], "; ".join(ldid_choices) or "no 'Hash choices' line"))

    try:
        sl = slices(data)
    except ValueError as e:
        add("== Mach-O parse ==")
        add("ERROR: %s" % e)
        results.append(("Mach-O parses", False, str(e)))
        return finish(args, lines, results)
    m = MachO(sl[0][2])
    add("== Mach-O summary (parsed by tools/macho_tool.py) ==")
    lines.extend(describe(m, args.binary))
    add("")
    for name, ok, detail in gates_for(m, sl):
        results.append((name, ok, detail))
    return finish(args, lines, results)


def finish(args, lines, results):
    add = lines.append
    add("== gates ==")
    failed = 0
    for name, ok, detail in results:
        add("[%s] %s%s" % ("PASS" if ok else "FAIL", name, (" -- " + detail) if detail else ""))
        if not ok:
            failed += 1
    add("RESULT: %s (%d of %d gates failed)" % ("PASS" if failed == 0 else "FAIL", failed, len(results)))
    text = "\n".join(lines) + "\n"
    os.makedirs(os.path.dirname(os.path.abspath(args.out)), exist_ok=True)
    with open(args.out, "w", encoding="utf-8") as f:
        f.write(text)
    sys.stdout.write(text)
    return 0 if failed == 0 else 1


def main(argv):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)

    p = sub.add_parser("archs")
    p.add_argument("--require", metavar="ARCH")
    p.add_argument("files", nargs="+")
    p.set_defaults(fn=cmd_archs)

    p = sub.add_parser("dump")
    p.add_argument("file")
    p.set_defaults(fn=cmd_dump)

    p = sub.add_parser("report")
    p.add_argument("--binary", required=True)
    p.add_argument("--tools", required=True, help="directory with arm-apple-darwin11-{otool,nm,lipo}")
    p.add_argument("--ld", required=True)
    p.add_argument("--ldid", required=True)
    p.add_argument("--clang", default="clang")
    p.add_argument("--sdk-info", default=os.environ.get("PT_SDK_INFO", ""))
    p.add_argument("--out", required=True)
    p.set_defaults(fn=cmd_report)

    args = ap.parse_args(argv)
    return args.fn(args)


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
