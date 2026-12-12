"""Minimal 32-bit little-endian Mach-O reader for symbolicating iOS 4 crash frames (stdlib only).

Usage:
  python -I macho_sym.py IMAGE LOAD_BASE_HEX ADDR_HEX [ADDR_HEX ...]   symbol, segment and file offset for each address
  python -I macho_sym.py IMAGE --uuid                                   the LC_UUID (hex, as crash reports show it)
  python -I macho_sym.py IMAGE --cstring ADDR_HEX [LOAD_BASE_HEX]       the C string at an address (e.g. a SEL)

LOAD_BASE is the address where the image is loaded (the crash report's "image range" start). The slide is
LOAD_BASE minus the __TEXT vmaddr, so an address in the crash frame maps to the file's own addresses.
"""
import bisect
import struct
import sys

LC_SEGMENT = 0x1
LC_SYMTAB = 0x2
LC_UUID = 0x1b
N_TYPE = 0x0e
N_SECT = 0x0e


class Image(object):
    def __init__(self, path):
        with open(path, "rb") as f:
            self.data = f.read()
        d = self.data
        magic = struct.unpack_from("<I", d, 0)[0]
        if magic != 0xFEEDFACE:
            raise SystemExit("not a thin 32-bit Mach-O (magic %08x): %s" % (magic, path))
        ncmds = struct.unpack_from("<I", d, 16)[0]
        self.uuid = ""
        self.segments = []   # dicts: name, vmaddr, vmsize, fileoff, filesize
        self.syms = []       # (address, name), sorted by address
        symtab = None
        off = 28
        for _ in range(ncmds):
            cmd, cmdsize = struct.unpack_from("<2I", d, off)
            if cmd == LC_SEGMENT:
                segname = d[off + 8:off + 24].split(b"\0", 1)[0].decode("ascii", "replace")
                vmaddr, vmsize, fileoff, filesize = struct.unpack_from("<4I", d, off + 24)
                self.segments.append({"name": segname, "vmaddr": vmaddr, "vmsize": vmsize,
                                      "fileoff": fileoff, "filesize": filesize})
            elif cmd == LC_SYMTAB:
                symtab = struct.unpack_from("<4I", d, off + 8)
            elif cmd == LC_UUID:
                self.uuid = d[off + 8:off + 24].hex()
            off += cmdsize
        if symtab is not None:
            symoff, nsyms, stroff, strsize = symtab
            for i in range(nsyms):
                p = symoff + 12 * i
                n_strx, n_type, n_sect, n_desc, n_value = struct.unpack_from("<IBBHI", d, p)
                if (n_type & N_TYPE) != N_SECT or n_strx == 0:
                    continue
                start = stroff + n_strx
                name = d[start:d.index(b"\0", start)].decode("ascii", "replace")
                self.syms.append((n_value, name))
        self.syms.sort()
        self.addrs = [a for a, _ in self.syms]
        text = [s for s in self.segments if s["name"] == "__TEXT"]
        self.text_vmaddr = text[0]["vmaddr"] if text else 0

    def vm_of(self, addr, load_base):
        return addr - (load_base - self.text_vmaddr)

    def segment_of(self, vm):
        for s in self.segments:
            if s["vmaddr"] <= vm < s["vmaddr"] + s["vmsize"]:
                return s
        return None

    def file_offset(self, vm):
        s = self.segment_of(vm)
        if s is None or vm - s["vmaddr"] >= s["filesize"]:
            return None
        return s["fileoff"] + (vm - s["vmaddr"])

    def symbol_of(self, vm):
        i = bisect.bisect_right(self.addrs, vm) - 1
        if i < 0:
            return None
        a, name = self.syms[i]
        return name, vm - a

    def cstring_at_file(self, fo):
        end = self.data.index(b"\0", fo)
        return self.data[fo:end].decode("utf-8", "replace")


def main(argv):
    if len(argv) < 3:
        print(__doc__)
        return 2
    img = Image(argv[1])
    if argv[2] == "--uuid":
        print(img.uuid)
        return 0
    if argv[2] == "--cstring":
        addr = int(argv[3], 16)
        base = int(argv[4], 16) if len(argv) > 4 else None
        vm = addr if base is None else img.vm_of(addr, base)
        fo = img.file_offset(vm)
        print("vm 0x%08x file 0x%x: %r" % (vm, fo or -1, img.cstring_at_file(fo) if fo is not None else None))
        return 0
    base = int(argv[2], 16)
    print("image %s  uuid %s  __TEXT vmaddr 0x%x  slide 0x%x" % (argv[1], img.uuid, img.text_vmaddr,
                                                                 base - img.text_vmaddr))
    for a in argv[3:]:
        addr = int(a, 16)
        vm = img.vm_of(addr, base)
        seg = img.segment_of(vm)
        sym = img.symbol_of(vm)
        fo = img.file_offset(vm)
        print("0x%08x  vm 0x%08x  %s  file %s  %s" % (
            addr, vm, seg["name"] if seg else "?", ("0x%x" % fo) if fo is not None else "-",
            ("%s+%d" % sym) if sym else "?"))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
