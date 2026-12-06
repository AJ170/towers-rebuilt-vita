"""Summarise .BF? bundles (independent of src/game/bundle.c; tests/bundle_check prints the
same lines, so the two can be diffed).

    python -I tools/formats/bff.py <file or folder> ...

Per file: name, size, entries, then "tag:count" sorted by tag, and the CRC32 of the
(tag, offset, size) triples.
"""
import os
import struct
import sys
import zlib


def summary(path):
    d = open(path, "rb").read()
    if len(d) < 12 or d[0] != 9:
        return "%s not-a-bundle" % os.path.basename(path)
    t = struct.unpack_from("<I", d, 4)[0]
    n = struct.unpack_from("<I", d, t)[0]
    ents = [struct.unpack_from("<3I", d, t + 4 + 12 * i) for i in range(n)]
    offs = [e[1] for e in ents]
    tags = {}
    crc = 0
    for tag, off, _ in ents:
        end = min([o for o in offs if off < o < t] + [t])
        tags[tag] = tags.get(tag, 0) + 1
        crc = zlib.crc32(struct.pack("<3I", tag, off, end - off), crc)
    return "%s %d %d %s %08x" % (os.path.basename(path), len(d), n,
                                 ",".join("%d:%d" % (k, tags[k]) for k in sorted(tags)), crc)


def main():
    files = []
    for a in sys.argv[1:]:
        if os.path.isdir(a):
            files += sorted(os.path.join(a, f) for f in os.listdir(a)
                            if f.lower()[-4:-1] == ".bf")
        else:
            files.append(a)
    for f in files:
        print(summary(f))


if __name__ == "__main__":
    main()
