"""Symbolicate addresses in an iOS 4 (armv6) dyld shared cache image, reading the cache file directly (stdlib only).

The cache has absolute (prelinked) vmaddrs, one shared __LINKEDIT (its symtab offsets are cache-file offsets), and a
mapping table (dyld_cache_mapping_info v1: address, size, fileOffset as 64-bit values). So:
  - a process address is the vmaddr itself (no slide);
  - its bytes are at mapping.fileOffset + (addr - mapping.address) in the cache file.

Usage:
  python -I cache_sym.py CACHE NAME_SUBSTRING --uuid
  python -I cache_sym.py CACHE NAME_SUBSTRING ADDR_HEX [ADDR_HEX ...]    nearest symbol (name+offset) per address
  python -I cache_sym.py CACHE NAME_SUBSTRING --cstring ADDR_HEX          the C string at an address
(CACHE is the phone's /System/Library/Caches/com.apple.dyld/dyld_shared_cache_armv6, pulled with dev.py pull --afc2.)
"""
import bisect
import struct
import sys

LC_SEGMENT = 0x1
LC_SYMTAB = 0x2
LC_UUID = 0x1b
N_TYPE = 0x0e
N_SECT = 0x0e


def u32(d, o):
    return struct.unpack_from("<I", d, o)[0]


class Cache(object):
    def __init__(self, path, needle):
        with open(path, "rb") as f:
            self.d = f.read()
        d = self.d
        mo, mc, io, ic = [u32(d, 16 + 4 * i) for i in range(4)]
        self.maps = []
        for i in range(mc):
            a, sz, fo, mp, ip = struct.unpack_from("<QQQII", d, mo + 32 * i)
            self.maps.append((a, sz, fo))
        base = None
        for i in range(ic):
            address, modtime, inode, pfo, pad = struct.unpack_from("<QQQII", d, io + 32 * i)
            path_s = d[pfo:d.index(b"\0", pfo)].decode("ascii", "replace")
            if needle in path_s and path_s.startswith("/"):
                base = address
                self.name = path_s
                break
        if base is None:
            raise SystemExit("no image whose path contains %r" % needle)
        self.header = self.file_of(base)
        self.uuid = ""
        self.segments = []
        self.syms = []
        ncmds = u32(d, self.header + 16)
        off = self.header + 28
        symtab = None
        for _ in range(ncmds):
            cmd, cmdsize = struct.unpack_from("<2I", d, off)
            if cmd == LC_SEGMENT:
                segname = d[off + 8:off + 24].split(b"\0", 1)[0].decode("ascii", "replace")
                vmaddr, vmsize, fileoff, filesize = struct.unpack_from("<4I", d, off + 24)
                self.segments.append((segname, vmaddr, vmsize))
            elif cmd == LC_SYMTAB:
                symtab = struct.unpack_from("<4I", d, off + 8)
            elif cmd == LC_UUID:
                self.uuid = d[off + 8:off + 24].hex()
            off += cmdsize
        if symtab is not None:
            symoff, nsyms, stroff, strsize = symtab
            for i in range(nsyms):
                n_strx, n_type, n_sect, n_desc, n_value = struct.unpack_from("<IBBHI", d, symoff + 12 * i)
                if (n_type & N_TYPE) != N_SECT or n_strx == 0:
                    continue
                start = stroff + n_strx
                self.syms.append((n_value, d[start:d.index(b"\0", start)].decode("ascii", "replace")))
        self.syms.sort()
        self.addrs = [a for a, _ in self.syms]

    def file_of(self, addr):
        for a, sz, fo in self.maps:
            if a <= addr < a + sz:
                return fo + (addr - a)
        return None

    def symbol_of(self, addr):
        i = bisect.bisect_right(self.addrs, addr) - 1
        if i < 0:
            return None
        a, name = self.syms[i]
        return "%s+%d" % (name, addr - a)

    def segment_of(self, addr):
        for name, vmaddr, vmsize in self.segments:
            if vmaddr <= addr < vmaddr + vmsize:
                return name
        return "?"


def main(argv):
    cache = Cache(argv[1], argv[2])
    rest = argv[3:]
    if not rest:
        print(__doc__)
        return 2
    if rest[0] == "--uuid":
        print("%s uuid %s" % (cache.name, cache.uuid))
        return 0
    if rest[0] == "--cstring":
        addr = int(rest[1], 16)
        fo = cache.file_of(addr)
        end = cache.d.index(b"\0", fo)
        print("0x%08x (file 0x%x): %r" % (addr, fo, cache.d[fo:end].decode("utf-8", "replace")))
        return 0
    for a in rest:
        addr = int(a, 16)
        print("0x%08x  %s  %s" % (addr, cache.segment_of(addr), cache.symbol_of(addr) or "?"))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
