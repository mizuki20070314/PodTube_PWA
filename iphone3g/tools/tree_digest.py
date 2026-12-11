#!/usr/bin/env python3
"""Deterministic digest of a directory tree, used to pin the cached iOS SDK.

The digest is the sha256 of a sorted manifest with one line per entry:
    <relative path> TAB <kind> TAB <size> TAB <content sha256 | symlink target>
Kinds are file, dir, link and other. Top-level dot-files (our own stamp) are skipped.
Standard library only.

    tree_digest.py [--manifest] DIR     print the digest (or the manifest)
"""

import hashlib
import os
import sys


def sha256_file(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def manifest(root):
    entries = []
    for dirpath, dirnames, filenames in os.walk(root, followlinks=False):
        for name in dirnames + filenames:
            full = os.path.join(dirpath, name)
            rel = os.path.relpath(full, root).replace(os.sep, "/")
            if rel.startswith(".") and "/" not in rel:
                continue  # top-level stamp files (e.g. .pt-archive-sha256)
            if os.path.islink(full):
                entries.append((rel, "link", 0, os.readlink(full)))
            elif os.path.isdir(full):
                entries.append((rel, "dir", 0, ""))
            elif os.path.isfile(full):
                entries.append((rel, "file", os.path.getsize(full), sha256_file(full)))
            else:
                entries.append((rel, "other", 0, ""))
    entries.sort()
    return ["%s\t%s\t%d\t%s" % e for e in entries]


def main(argv):
    show_manifest = "--manifest" in argv
    args = [a for a in argv if a != "--manifest"]
    if len(args) != 1:
        print(__doc__, file=sys.stderr)
        return 2
    lines = manifest(args[0])
    if show_manifest:
        print("\n".join(lines))
        return 0
    digest = hashlib.sha256(("\n".join(lines) + "\n").encode("utf-8")).hexdigest()
    print(digest)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
