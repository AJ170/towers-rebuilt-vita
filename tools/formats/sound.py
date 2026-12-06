"""Decode the game's sound banks to WAV (no external packages).

    python -I tools/formats/sound.py [-o DIR] [--check] <file | folder | ps2 | xbox | all> ...

  --check   parse every bank and decode only the first block of each sound (fast run over
            the whole disc); without it every sound is decoded and written as WAV.

PS2 (disc SOUND/):
  .MSH + .MSB   sound-effect bank per level. MSH = {u32 file size (padded to 64), u32 ?
                (4..52), u32 count} then
                count x {u32 size, u32 sound id, u32 offset in MSB, u32 sample rate}; MSB =
                the sounds as raw SPU ADPCM (mono). Output: <bank>/<id>.wav
  .MIB          a stream (music, ambience, speech): raw SPU ADPCM; 1, 2 or 4 channels,
                each channel in turn for one block of `interleave` bytes. Parameters from
                STRMHDRS.HDL ("FSTR", u32 1, u32 count, u32 0, then count x 20 bytes {u32
                name hash, u32 header offset (from the file start), 12 bytes 0}; header
                {u32 0x40, u32 0x20 / 0x24, u32 channels, u32 rate, u32 interleave, ...,
                +0x40 / +0x44 counts of extra tables}). Name hash (ClMStream::getHeaderData
                PS2 0x1fa040): h = h + c + (h << (c & 7)) over "<name>.mih" in lower case.
                Matches 514 of the 669 streams; the others (no header, or 8.3-shortened
                names like AMO~VO12) fall back to TOPCELEB.MIH-style .MIH files or to
                detecting stereo from the block seams. 4-channel streams (111, the
                level music) are written as 4-channel WAV: a stereo music pair (volume
                group 0) and a stereo ambience pair (group 1).
                Header rest (ClMStream::processHeaderData 0x1f8200 / tickPlaying 0x1f75c0):
                +0x40 track count, +0x44 cue count, +0x48 fade-in ms (next track), +0x4c
                switch time ms, +0x50 fade-out ms; +0x54 tracks {u32 volume group (0 music,
                1 effects, 2 voice: which volume sliders apply), u32 channels}, then cues
                {u32 time ms, u32 fade-out ms} = where the music may change to the next
                queued track. Written next to the WAV as <name>.json.
  SPU ADPCM: 16-byte frames {u8 shift | filter << 4, u8 flags, 14 bytes = 28 4-bit samples}.
Xbox (disc SOUND/):
  .xwb  XACT wave bank "WBND".
        version 1 (WB_<level>, in memory): u32 0 flags, u32 count, char name[64], then count x
          {u32 format, u32 offset, u32 length, u32 loop start, u32 loop length} at 0x50;
          data at file end - (last offset + length). format: bit 0 = ADPCM, bits 1-3 =
          channels, bits 4+ = sample rate.
        version 2 (S_WB_<level>, streamed): u32 entries offset (+16), u32 entries length
          (+20), u32 data offset (+32); entries 24 bytes {u32 flags, u32 format, u32 offset,
          u32 length, loop start, loop length}; format: bits 0-1 = tag (1 = ADPCM), 2-4 =
          channels, 5-30 = rate.
        Xbox ADPCM = IMA ADPCM, 36-byte blocks per channel (4-byte header: i16 sample,
          u8 step index, u8 0; then 32 bytes = 64 samples; stereo data interleaved per 4 bytes).
  .xsb  XACT sound bank "SDBK" (cue -> sound -> wave tables, docs/formats.md), .tbl = the game's cue name table;
        not needed to decode audio.
"""
import argparse
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import bfutil  # noqa: E402

# ------------------------------------------------------------------ SPU ADPCM

_SPU_F = [(0, 0), (60, 0), (115, -52), (98, -55), (122, -60)]


def spu_decode(data, hist=None):
    """Decode raw SPU ADPCM frames -> list of int16 samples. hist = [s1, s2] carried over."""
    s1, s2 = hist if hist else (0, 0)
    out = []
    ap = out.append
    for f in range(0, len(data) - 15, 16):
        sh = data[f] & 15
        flt = data[f] >> 4
        if flt > 4:
            flt = 0
        f0, f1 = _SPU_F[flt]
        sh = 12 - sh if sh <= 12 else 0          # sample = (nibble << 12) >> shift
        for b in data[f + 2:f + 16]:
            for nib in (b & 15, b >> 4):
                v = ((nib - 16 if nib & 8 else nib) << sh) + ((s1 * f0 + s2 * f1 + 32) >> 6)
                v = -32768 if v < -32768 else 32767 if v > 32767 else v
                ap(v)
                s2, s1 = s1, v
    if hist is not None:
        hist[0], hist[1] = s1, s2
    return out


# ------------------------------------------------------------------ IMA ADPCM (Xbox)

_IMA_STEP = [7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45, 50, 55,
             60, 66, 73, 80, 88, 97, 107, 118, 130, 143, 157, 173, 190, 209, 230, 253, 279, 307,
             337, 371, 408, 449, 494, 544, 598, 658, 724, 796, 876, 963, 1060, 1166, 1282,
             1411, 1552, 1707, 1878, 2066, 2272, 2499, 2749, 3024, 3327, 3660, 4026, 4428,
             4871, 5358, 5894, 6484, 7132, 7845, 8630, 9493, 10442, 11487, 12635, 13899,
             15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794, 32767]
_IMA_IDX = [-1, -1, -1, -1, 2, 4, 6, 8]


def xbox_adpcm_decode(data, ch):
    """-> list of interleaved int16 samples (65 per channel per 36*ch-byte block)."""
    out = []
    bs = 36 * ch
    for b in range(0, len(data) - bs + 1, bs):
        chans = []
        for c in range(ch):
            pred, idx = struct.unpack_from("<hB", data, b + 4 * c)
            idx = min(idx, 88)
            smp = [pred]
            for k in range(8):                       # 8 chunks of 4 bytes per channel
                q = b + 4 * ch + 4 * (k * ch + c)
                for byte in data[q:q + 4]:
                    for nib in (byte & 15, byte >> 4):
                        st = _IMA_STEP[idx]
                        d = st >> 3
                        if nib & 1:
                            d += st >> 2
                        if nib & 2:
                            d += st >> 1
                        if nib & 4:
                            d += st
                        pred = pred - d if nib & 8 else pred + d
                        pred = -32768 if pred < -32768 else 32767 if pred > 32767 else pred
                        idx += _IMA_IDX[nib & 7]
                        idx = 0 if idx < 0 else 88 if idx > 88 else idx
                        smp.append(pred)
            chans.append(smp)
        for i in range(65):
            for c in range(ch):
                out.append(chans[c][i])
    return out


# ------------------------------------------------------------------ WAV


def write_wav(path, rate, ch, samples):
    os.makedirs(os.path.dirname(os.path.abspath(path)), exist_ok=True)
    pcm = struct.pack("<%dh" % len(samples), *samples)
    with open(path, "wb") as f:
        f.write(b"RIFF" + struct.pack("<I", 36 + len(pcm)) + b"WAVEfmt " +
                struct.pack("<IHHIIHH", 16, 1, ch, rate, rate * ch * 2, ch * 2, 16) +
                b"data" + struct.pack("<I", len(pcm)) + pcm)


# ------------------------------------------------------------------ banks


def ps2_msh(path):
    """-> [(id, offset, size, rate)] from a .MSH."""
    h = open(path, "rb").read()
    fsize, ver, n = struct.unpack_from("<3I", h, 0)
    if fsize != len(h) or 12 + 16 * n > len(h):
        raise ValueError("%s: unexpected MSH header %d/%d/%d" % (path, fsize, ver, n))
    out = []
    for i in range(n):
        size, sid, off, rate = struct.unpack_from("<4I", h, 12 + 16 * i)
        out.append((sid, off, size, rate))
    return out


def sound_table(level):
    """The Xbox disc's SOUND/<level>.tbl (read by ClSoundXbox::loadSoundInRAMBank 0xef280):
    {u32 0xDEADBEEF, u32 count, then count x {u32 sound id, u32 value}}. In 13 of the 15 files
    value = the wave's index in WB_<level>.xwb (how the Xbox finds a game sound id); in 01WEAT1
    and 02GATE2 it is instead the offset of the sound's name (names follow the table).
    The ids are the game's sound ids, the same as the PS2 banks' (.MSH) ids.
    -> ({id: wave index}, {id: name})"""
    p = os.path.join(bfutil.XBOX_ROOT, "SOUND", level + ".tbl")
    if not os.path.exists(p):
        return {}, {}
    b = open(p, "rb").read()
    n = struct.unpack_from("<I", b, 4)[0]
    ents = [struct.unpack_from("<II", b, 8 + 8 * k) for k in range(n)]
    if len(b) == 8 + 8 * n:
        return dict(ents), {}
    base = 8 + 8 * n
    return {}, {sid: b[base + off:].split(bytes([0]))[0].decode("latin-1") for sid, off in ents}


_names = None


def sound_names():
    """Sound id -> name, from the two .tbl files that carry names (ids are shared between
    levels: e.g. 1 = AragornVoxAttack5 everywhere)."""
    global _names
    if _names is None:
        _names = {}
        for lv in ("01WEAT1", "02GATE2"):
            _names.update(sound_table(lv)[1])
    return _names


def _safe(nm):
    return "".join(c if c.isalnum() or c in "_-" else "_" for c in nm)


def do_ps2_bank(msh, outdir, check):
    msb = msh[:-1] + ("B" if msh[-1] == "H" else "b")
    data = open(msb, "rb").read()
    ents = ps2_msh(msh)
    names = sound_names()
    n = 0
    for sid, off, size, rate in ents:
        if off + size > len(data) or size % 16 or not 4000 <= rate <= 48000:
            raise ValueError("%s: bad entry id %d (off %d size %d rate %d)" % (msh, sid, off, size, rate))
        chunk = data[off:off + (16 * 64 if check else size)]
        s = spu_decode(chunk)
        if not check:
            nm = _safe(names.get(sid, ""))
            write_wav(os.path.join(outdir, os.path.basename(msh)[:-4],
                                   "%04d%s.wav" % (sid, "_" + nm if nm else "")), rate, 1, s)
        n += 1
    return n, "%d sounds (%d named)" % (n, sum(1 for e in ents if e[0] in names))


def stereo_corr(left, right):
    n = min(len(left), len(right))
    if n == 0:
        return 0.0
    sl = sum(left[:n]) / n
    sr = sum(right[:n]) / n
    num = sum((left[i] - sl) * (right[i] - sr) for i in range(n))
    dl = sum((x - sl) ** 2 for x in left[:n]) ** 0.5
    dr = sum((x - sr) ** 2 for x in right[:n]) ** 0.5
    return num / (dl * dr) if dl and dr else 0.0


def seam_ratio(data, il, limit=0x40000):
    """Decode as mono and compare the sample jumps at multiples of il bytes with the
    average jump: interleaved stereo shows clear seams (ratio well above 1)."""
    n = min(len(data), limit)
    m = spu_decode(data[:n])
    d = [abs(m[i] - m[i - 1]) for i in range(1, len(m))]
    avg = sum(d) / max(1, len(d)) or 1
    pos = [(k * il // 16) * 28 for k in range(1, n // il)]
    j = [d[q - 1] for q in pos if 0 < q < len(d)]
    return (sum(j) / len(j) / avg) if j else 0.0


_stream_headers = {}


def stream_name_hash(name):
    h = 0
    for c in name.lower().encode("latin-1"):
        h = (h + c + (h << (c & 7))) & 0xffffffff
    return h


def stream_header(path):
    """(channels, rate, interleave) for a .MIB from STRMHDRS.HDL in the same folder, or None."""
    d = os.path.dirname(os.path.abspath(path))
    if d not in _stream_headers:
        tab = {}
        hdl = os.path.join(d, "STRMHDRS.HDL")
        if os.path.exists(hdl):
            b = open(hdl, "rb").read()
            if b[:4] == b"FSTR":
                for i in range(struct.unpack_from("<I", b, 8)[0]):
                    h, off = struct.unpack_from("<II", b, 16 + 20 * i)
                    tab[h] = (b, off)
        _stream_headers[d] = tab
    name = os.path.splitext(os.path.basename(path))[0]
    e = _stream_headers[d].get(stream_name_hash(name + ".mih"))
    return struct.unpack_from("<III", e[0], e[1] + 8) if e else None


GROUPS = {0: "music", 1: "effects", 2: "voice"}


def stream_info(path):
    """The full STRMHDRS.HDL entry of a .MIB as a dict (tracks, fades, cue points), or None."""
    if stream_header(path) is None:
        return None
    d = os.path.dirname(os.path.abspath(path))
    name = os.path.splitext(os.path.basename(path))[0]
    b, off = _stream_headers[d][stream_name_hash(name + ".mih")]
    w = struct.unpack_from("<21I", b, off)
    ntr, ncue = w[16], w[17]
    tracks = [struct.unpack_from("<II", b, off + 0x54 + 8 * j) for j in range(ntr)]
    cues = [struct.unpack_from("<II", b, off + 0x54 + 8 * ntr + 8 * j) for j in range(ncue)]
    return {"channels": w[2], "rate": w[3], "interleave": w[4],
            "tracks": [{"group": GROUPS.get(g, g), "channels": c} for g, c in tracks],
            "fade_in_ms": w[18], "switch_ms": w[19], "fade_out_ms": w[20],
            "cues": [{"time_ms": t, "fade_out_ms": f} for t, f in cues]}


def do_ps2_mib(path, outdir, check):
    """Streams: 1, 2 or 4 channels in il-byte blocks (parameters from STRMHDRS.HDL)."""
    rate, ch, il = 44100, 1, 0
    mih = path[:-1] + ("H" if path[-1] == "B" else "h")
    data = open(path, "rb").read()
    hdr = stream_header(path)
    if hdr:
        ch, rate, il = hdr
        if not check:
            import json
            os.makedirs(os.path.join(outdir, "MIB"), exist_ok=True)
            with open(os.path.join(outdir, "MIB", os.path.basename(path)[:-4] + ".json"), "w") as f:
                json.dump(stream_info(path), f, indent=1)
    elif os.path.exists(mih):
        _, _, ch, rate, il = struct.unpack_from("<5I", open(mih, "rb").read(), 0)
    else:
        best = max((seam_ratio(data, c), c) for c in (0x8000, 0x61c0))
        if best[0] > 2.5:
            ch, il = 2, best[1]
    if ch == 1:
        n = len(data) if not check else 0x800
        s = spu_decode(data[:n])
        if not check:
            write_wav(os.path.join(outdir, "MIB", os.path.basename(path)[:-4] + ".wav"), rate, 1, s)
        return 1, "stream mono %d Hz, %.1f s" % (rate, len(data) / 16 * 28 / rate)
    nblk = (len(data) + il * ch - 1) // (il * ch)
    if check:
        nblk = min(nblk, 2)
    hist = [[0, 0] for _ in range(ch)]
    chans = [[] for _ in range(ch)]
    for b in range(nblk):
        for c in range(ch):
            q = (b * ch + c) * il
            chans[c] += spu_decode(data[q:q + il], hist[c])
    n = min(len(x) for x in chans)
    if not check:
        inter = [chans[c][i] for i in range(n) for c in range(ch)]
        write_wav(os.path.join(outdir, "MIB", os.path.basename(path)[:-4] + ".wav"), rate, ch, inter)
    return 1, "stream %d ch %d Hz, interleave 0x%x, %.1f s%s" % (
        ch, rate, il, len(data) / 16 * 28 / rate / ch, "" if hdr else " (no STRMHDRS entry)")


def xwb_entries(path):
    f = open(path, "rb")
    h = f.read(0x10000)
    size = os.path.getsize(path)
    if h[:4] != b"WBND":
        raise ValueError("%s: not a wave bank" % path)
    ver = struct.unpack_from("<I", h, 4)[0]
    out = []
    if ver == 1:
        n = struct.unpack_from("<I", h, 12)[0]
        raw = [struct.unpack_from("<5I", h, 0x50 + 20 * i) for i in range(n)]
        base = size - max(e[1] + e[2] for e in raw)
        for i, (fmt, off, ln, _, _) in enumerate(raw):
            out.append((i, fmt & 1, (fmt >> 1) & 7, fmt >> 4, base + off, ln))
    elif ver == 2:
        eo, el = struct.unpack_from("<II", h, 16)
        d0 = struct.unpack_from("<I", h, 32)[0]
        for i in range(el // 24):
            _, fmt, off, ln, _, _ = struct.unpack_from("<6I", h, eo + 24 * i)
            out.append((i, 1 if fmt & 3 == 1 else 0, (fmt >> 2) & 7, (fmt >> 5) & 0x3ffff, d0 + off, ln))
    else:
        raise ValueError("%s: wave bank version %d" % (path, ver))
    return ver, out


def do_xwb(path, outdir, check):
    ver, ents = xwb_entries(path)
    size = os.path.getsize(path)
    name = os.path.basename(path)[:-4]
    ids = {}
    if name.upper().startswith("WB_"):
        ids = {w: sid for sid, w in sound_table(name[3:].upper())[0].items()}
    names = sound_names()
    with open(path, "rb") as f:
        for i, adpcm, ch, rate, off, ln in ents:
            if not adpcm or not 1 <= ch <= 6 or not 4000 <= rate <= 48000:
                raise ValueError("%s entry %d: format adpcm=%d ch=%d rate=%d" % (path, i, adpcm, ch, rate))
            if off + ln > size or ln % (36 * ch):
                raise ValueError("%s entry %d: off %d len %d (file %d)" % (path, i, off, ln, size))
            f.seek(off)
            data = f.read(36 * ch if check else ln)
            s = xbox_adpcm_decode(data, ch)
            if not check:
                tag = ""
                if i in ids:
                    tag = "_id%04d" % ids[i] + ("_" + _safe(names[ids[i]]) if ids[i] in names else "")
                write_wav(os.path.join(outdir, name, "%04d%s.wav" % (i, tag)), rate, ch, s)
    return len(ents), "v%d, %d sounds" % (ver, len(ents))


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("inputs", nargs="+")
    ap.add_argument("-o", default="out/sound")
    ap.add_argument("--check", action="store_true")
    args = ap.parse_args()
    files = []
    for a in args.inputs:
        roots = []
        if a in ("ps2", "all"):
            roots.append(os.path.join(bfutil.PS2_ROOT, "SOUND"))
        if a in ("xbox", "all"):
            roots.append(os.path.join(bfutil.XBOX_ROOT, "SOUND"))
        if not roots:
            roots = [a]
        for r in roots:
            if os.path.isdir(r):
                files += sorted(os.path.join(r, f) for f in os.listdir(r))
            else:
                files.append(r)
    total = err = banks = 0
    for f in files:
        ext = f.lower().rsplit(".", 1)[-1]
        plat = bfutil.platform_of(f)
        out = os.path.join(args.o, plat)
        try:
            if ext == "msh":
                n, msg = do_ps2_bank(f, out, args.check)
            elif ext == "mib":
                n, msg = do_ps2_mib(f, out, args.check)
            elif ext == "xwb":
                n, msg = do_xwb(f, out, args.check)
            else:
                continue
        except Exception as e:
            err += 1
            print("ERROR %s: %s" % (os.path.basename(f), e))
            continue
        banks += 1
        total += n
        print("%s: %s" % (os.path.basename(f), msg))
    print("== %d files, %d sounds, %d errors" % (banks, total, err))


if __name__ == "__main__":
    main()
