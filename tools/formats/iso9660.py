"""Extract (or list) an ISO 9660 image such as a PS2 DVD.

    python -I tools/formats/iso9660.py <image.iso> <out_dir> [--list]
"""
import os
import struct
import sys

SECTOR = 2048


def walk(f, lba, size, path, out):
    f.seek(lba * SECTOR)
    data = f.read(size)
    pos = 0
    while pos < len(data):
        n = data[pos]
        if n == 0:  # rest of this sector is padding
            pos = (pos // SECTOR + 1) * SECTOR
            continue
        rec = data[pos:pos + n]
        ext = struct.unpack_from("<I", rec, 2)[0]
        length = struct.unpack_from("<I", rec, 10)[0]
        flags = rec[25]
        name = rec[33:33 + rec[32]]
        pos += n
        if name in (b"\0", b"\1"):
            continue
        name = name.decode("latin-1").split(";")[0]
        full = path + "/" + name if path else name
        if flags & 2:
            walk(f, ext, length, full, out)
        else:
            out.append((full, ext, length))


def main():
    img, out_dir = sys.argv[1], sys.argv[2]
    with open(img, "rb") as f:
        f.seek(16 * SECTOR)
        pvd = f.read(SECTOR)
        assert pvd[1:6] == b"CD001", "not ISO 9660"
        root = pvd[156:156 + 34]
        files = []
        walk(f, struct.unpack_from("<I", root, 2)[0], struct.unpack_from("<I", root, 10)[0], "", files)
        files.sort()
        for name, lba, length in files:
            if "--list" in sys.argv:
                print("%10d  %s" % (length, name))
                continue
            dst = os.path.join(out_dir, name)
            os.makedirs(os.path.dirname(dst) or out_dir, exist_ok=True)
            f.seek(lba * SECTOR)
            with open(dst, "wb") as o:
                left = length
                while left:
                    chunk = f.read(min(left, 1 << 22))
                    o.write(chunk)
                    left -= len(chunk)
        print("%d files, %d bytes" % (len(files), sum(x[2] for x in files)))


if __name__ == "__main__":
    main()
