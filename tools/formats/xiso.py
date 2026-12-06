"""Extract an Xbox XDVDFS image (.xiso.iso / redump .iso) to a folder.

    python -I tools/formats/xiso.py <image.iso> <out_dir> [--list]
"""
import os
import struct
import sys

SECTOR = 2048
MAGIC = b"MICROSOFT*XBOX*MEDIA"
# where the volume descriptor can sit: plain xiso, redump game partition
BASES = [0, 0x18300000, 0xFD90000, 0x2080000]


def find_base(f):
    for base in BASES:
        f.seek(base + 32 * SECTOR)
        if f.read(20) == MAGIC:
            return base
    raise ValueError("no XDVDFS volume found")


def walk(f, base, sector, size, path, out):
    f.seek(base + sector * SECTOR)
    table = f.read(size)
    stack = [0]
    seen = set()
    while stack:
        off = stack.pop()
        if off in seen or off + 14 > len(table):
            continue
        seen.add(off)
        left, right, start, length, attr, nlen = struct.unpack_from("<HHIIBB", table, off)
        if left == 0xFFFF:
            continue
        name = table[off + 14: off + 14 + nlen].decode("latin-1")
        if left:
            stack.append(left * 4)
        if right:
            stack.append(right * 4)
        full = path + "/" + name if path else name
        if attr & 0x10:
            if length:
                walk(f, base, start, length, full, out)
        else:
            out.append((full, base + start * SECTOR, length))


def main():
    img, out_dir = sys.argv[1], sys.argv[2]
    list_only = "--list" in sys.argv
    with open(img, "rb") as f:
        base = find_base(f)
        f.seek(base + 32 * SECTOR + 20)
        root_sector, root_size = struct.unpack("<II", f.read(8))
        files = []
        walk(f, base, root_sector, root_size, "", files)
        files.sort()
        total = 0
        for name, pos, length in files:
            total += length
            if list_only:
                print("%10d  %s" % (length, name))
                continue
            dst = os.path.join(out_dir, name)
            os.makedirs(os.path.dirname(dst), exist_ok=True)
            f.seek(pos)
            with open(dst, "wb") as o:
                left = length
                while left:
                    chunk = f.read(min(left, 1 << 22))
                    o.write(chunk)
                    left -= len(chunk)
        print("%d files, %d bytes" % (len(files), total))


if __name__ == "__main__":
    main()
