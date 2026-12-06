"""Minimal 7z extractor for single-coder LZMA / LZMA2 archives (no 7-Zip needed).

Enough for the disc archives used by this project: one folder per file, coder LZMA or LZMA2,
optionally an LZMA-encoded header. Streams the output, so a 4 GB ISO needs little RAM.

    python -I tools/formats/un7z.py <archive.7z> <out_dir>
"""
import lzma
import os
import struct
import sys
import zlib

SIG = b"7z\xbc\xaf\x27\x1c"


class Reader:
    def __init__(self, data):
        self.d = data
        self.p = 0

    def byte(self):
        b = self.d[self.p]
        self.p += 1
        return b

    def num(self):
        first = self.byte()
        mask = 0x80
        value = 0
        for i in range(8):
            if not (first & mask):
                high = first & (mask - 1)
                return value | (high << (8 * i))
            value |= self.byte() << (8 * i)
            mask >>= 1
        return value

    def raw(self, n):
        b = self.d[self.p:self.p + n]
        self.p += n
        return b

    def bits(self, n):
        all_defined = self.byte()
        if all_defined:
            return [True] * n
        out, b, mask = [], 0, 0
        for _ in range(n):
            if mask == 0:
                b, mask = self.byte(), 0x80
            out.append(bool(b & mask))
            mask >>= 1
        return out


def read_streams_info(r):
    info = {"pack_pos": 0, "pack_sizes": [], "folders": [], "unpack_sizes": [],
            "substreams": None}
    while True:
        t = r.byte()
        if t == 0x00:
            return info
        if t == 0x06:  # PackInfo
            info["pack_pos"] = r.num()
            n = r.num()
            while True:
                t2 = r.byte()
                if t2 == 0x00:
                    break
                if t2 == 0x09:
                    info["pack_sizes"] = [r.num() for _ in range(n)]
                elif t2 == 0x0A:
                    defined = r.bits(n)
                    r.raw(4 * sum(defined))
        elif t == 0x07:  # UnpackInfo
            assert r.byte() == 0x0B
            nf = r.num()
            assert r.byte() == 0, "external folders not supported"
            for _ in range(nf):
                coders = []
                for _ in range(r.num()):
                    flag = r.byte()
                    cid = r.raw(flag & 0x0F)
                    assert not (flag & 0x10), "complex coders not supported"
                    props = r.raw(r.num()) if flag & 0x20 else b""
                    coders.append((cid, props))
                info["folders"].append(coders)
            assert r.byte() == 0x0C
            for f in info["folders"]:
                info["unpack_sizes"].append([r.num() for _ in f])
            while True:
                t2 = r.byte()
                if t2 == 0x00:
                    break
                if t2 == 0x0A:
                    defined = r.bits(nf)
                    r.raw(4 * sum(defined))
        elif t == 0x08:  # SubStreamsInfo: we only support one file per folder
            while True:
                t2 = r.byte()
                if t2 == 0x00:
                    break
                if t2 == 0x0D:
                    counts = [r.num() for _ in info["folders"]]
                    assert all(c == 1 for c in counts), "solid archives not supported"
                elif t2 == 0x0A:
                    n = len(info["folders"])
                    defined = r.bits(n)
                    r.raw(4 * sum(defined))
        else:
            raise ValueError("unknown streams-info id %#x" % t)


def make_decompressor(coder):
    cid, props = coder
    if cid == b"\x03\x01\x01":  # LZMA
        d = props[0]
        lc, lp, pb = d % 9, (d // 9) % 5, d // 45
        dict_size = struct.unpack("<I", props[1:5])[0]
        flt = {"id": lzma.FILTER_LZMA1, "dict_size": dict_size, "lc": lc, "lp": lp, "pb": pb}
    elif cid == b"\x21":  # LZMA2
        b = props[0]
        dict_size = (2 | (b & 1)) << (b // 2 + 11) if b < 40 else 0xFFFFFFFF
        flt = {"id": lzma.FILTER_LZMA2, "dict_size": dict_size}
    else:
        raise ValueError("unsupported coder %s" % cid.hex())
    return lzma.LZMADecompressor(lzma.FORMAT_RAW, filters=[flt])


def decode_folder(f, base, pack_pos, pack_size, coder, unpack_size, out):
    """Stream one folder into out.write(); returns CRC32 of the output."""
    dec = make_decompressor(coder)
    f.seek(base + pack_pos)
    left, done, crc = pack_size, 0, 0
    while left and done < unpack_size:
        chunk = f.read(min(left, 1 << 22))
        left -= len(chunk)
        data = dec.decompress(chunk)
        data = data[:unpack_size - done]
        done += len(data)
        crc = zlib.crc32(data, crc)
        out.write(data)
        if done >> 28 != (done - len(data)) >> 28:
            print("  %d MB" % (done >> 20), flush=True)
    assert done == unpack_size, (done, unpack_size)
    return crc


def read_header(f):
    head = f.read(32)
    assert head[:6] == SIG, "not a 7z archive"
    nho, nhs, _ = struct.unpack("<QQI", head[12:32])
    f.seek(32 + nho)
    hdr = f.read(nhs)
    if hdr[0] == 0x17:  # encoded header
        r = Reader(hdr)
        r.byte()
        si = read_streams_info(r)

        class Buf(list):
            write = list.append

        buf = Buf()
        decode_folder(f, 32, si["pack_pos"], si["pack_sizes"][0], si["folders"][0][0],
                      si["unpack_sizes"][0][0], buf)
        hdr = b"".join(buf)
    r = Reader(hdr)
    assert r.byte() == 0x01
    main, names = None, []
    while True:
        t = r.byte()
        if t == 0x00:
            break
        if t == 0x04:
            main = read_streams_info(r)
        elif t == 0x05:
            nfiles = r.num()
            while True:
                prop = r.byte()
                if prop == 0x00:
                    break
                size = r.num()
                body = r.raw(size)
                if prop == 0x11:  # names, UTF-16LE, external byte first
                    names = body[1:].decode("utf-16-le").split("\0")[:nfiles]
        else:
            raise ValueError("unsupported header id %#x" % t)
    return main, names


def main():
    arc, out_dir = sys.argv[1], sys.argv[2]
    os.makedirs(out_dir, exist_ok=True)
    with open(arc, "rb") as f:
        main_si, names = read_header(f)
        pos = main_si["pack_pos"]
        for i, coders in enumerate(main_si["folders"]):
            assert len(coders) == 1, "multi-coder folders not supported"
            name = names[i]
            dst = os.path.join(out_dir, name)
            os.makedirs(os.path.dirname(dst) or out_dir, exist_ok=True)
            size = main_si["unpack_sizes"][i][0]
            print("%s (%d bytes)" % (name, size), flush=True)
            with open(dst, "wb") as o:
                crc = decode_folder(f, 32, pos, main_si["pack_sizes"][i], coders[0], size, o)
            print("  done, CRC32 %08x" % crc)
            pos += main_si["pack_sizes"][i]


if __name__ == "__main__":
    main()
