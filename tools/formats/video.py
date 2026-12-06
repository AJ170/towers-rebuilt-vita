"""Convert the game's videos to MP4 (H.264 + AAC) for the Vita's hardware decoder.

    python -I tools/formats/video.py [-o DIR] [--ffmpeg PATH] [--only NAME ...] [--all-ps2]

Default set = every Xbox FMV/*.bik (the better source: 640x480, Bink audio 48 kHz stereo)
plus the three clips only the PS2 disc has (NEWLINE, SFSLOGO, TITLECRD). --all-ps2 also
converts every PS2 .FMV (for comparison).

Needs ffmpeg with libx264 (this PC: MSYS2, C:\\msys64\\mingw64\\bin\\ffmpeg.exe, found
automatically). ffmpeg reads Bink and the video part of the PS2 files (EA "MPCh" =
MPEG-2) itself; the PS2 sound (VBLK chunks, SPU ADPCM) is decoded here (sound.py) and
muxed in.

PS2 .FMV: chunks {char tag[4], u32 length incl. 8-byte head}: FHDR (u16 width, height at
+0xc), MPCh (one MPEG-2 picture each, 30 fps), VBLK (audio: SPU ADPCM, stereo, the two
channels interleaved in VBLK_IL-byte blocks, VBLK_RATE Hz).

Output settings: H.264 Main profile level 3.1, yuv420p, CRF 20 (max 3 Mbit/s), AAC-LC
160 kbit/s 48 kHz stereo, MP4 with the index at the front (+faststart).
"""
import argparse
import os
import shutil
import struct
import subprocess
import sys
import tempfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import bfutil  # noqa: E402
import sound  # noqa: E402

PS2_ONLY = ("NEWLINE", "SFSLOGO", "TITLECRD")
VBLK_IL = 0x2000      # set from the interleave test (docs/formats.md, Videos)
VBLK_RATE = 48000
FFMPEG_CANDIDATES = [r"C:\msys64\mingw64\bin\ffmpeg.exe", r"C:\msys64\ucrt64\bin\ffmpeg.exe"]

ENC = ["-c:v", "libx264", "-profile:v", "main", "-level", "3.1", "-pix_fmt", "yuv420p",
       "-crf", "20", "-maxrate", "3M", "-bufsize", "6M",
       "-c:a", "aac", "-b:a", "160k", "-ar", "48000", "-ac", "2", "-movflags", "+faststart"]


def find_ffmpeg(given):
    for c in ([given] if given else []) + FFMPEG_CANDIDATES + [shutil.which("ffmpeg") or ""]:
        if c and os.path.exists(c):
            return c
    raise SystemExit("ffmpeg not found (give --ffmpeg PATH)")


def run(ff, args):
    env = dict(os.environ)
    env["PATH"] = os.path.dirname(ff) + os.pathsep + env.get("PATH", "")   # MSYS2 DLLs
    r = subprocess.run([ff, "-hide_banner", "-loglevel", "error", "-y"] + args, env=env,
                       capture_output=True, text=True)
    if r.returncode:
        raise RuntimeError(r.stderr.strip()[-500:])


def ps2_audio(path):
    """-> interleaved int16 samples (stereo) from the VBLK chunks, or None if there are none."""
    d = open(path, "rb").read()
    i, v = 0, bytearray()
    while i + 8 <= len(d):
        tag = d[i:i + 4]
        ln = struct.unpack_from("<I", d, i + 4)[0]
        if ln < 8:
            break
        if tag == b"VBLK":
            v += d[i + 8:i + ln]
        i += ln
    if not v:
        return None
    hist = [[0, 0], [0, 0]]
    ch = [[], []]
    for q in range(0, len(v) - 2 * VBLK_IL + 1, 2 * VBLK_IL):
        for c in range(2):
            ch[c] += sound.spu_decode(bytes(v[q + c * VBLK_IL:q + (c + 1) * VBLK_IL]), hist[c])
    n = min(len(ch[0]), len(ch[1]))
    return [ch[k & 1][k >> 1] for k in range(2 * n)]


def convert(ff, src, dst):
    os.makedirs(os.path.dirname(os.path.abspath(dst)), exist_ok=True)
    if src.lower().endswith(".bik"):
        run(ff, ["-i", src] + ENC + [dst])
        return
    samples = ps2_audio(src)
    if samples is None:
        run(ff, ["-f", "ea", "-i", src] + ENC + [dst])
        return
    with tempfile.TemporaryDirectory() as td:
        wav = os.path.join(td, "a.wav")
        sound.write_wav(wav, VBLK_RATE, 2, samples)
        run(ff, ["-f", "ea", "-i", src, "-i", wav, "-map", "0:v:0", "-map", "1:a:0",
                 "-shortest"] + ENC + [dst])


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("-o", default="out/video")
    ap.add_argument("--ffmpeg")
    ap.add_argument("--only", nargs="*", help="base names to convert (e.g. death wea1_2)")
    ap.add_argument("--all-ps2", action="store_true")
    a = ap.parse_args()
    ff = find_ffmpeg(a.ffmpeg)
    xd = os.path.join(bfutil.XBOX_ROOT, "FMV")
    pd = os.path.join(bfutil.PS2_ROOT, "FMV")
    jobs = [(os.path.join(xd, f), os.path.join(a.o, f[:-4].lower() + ".mp4"))
            for f in sorted(os.listdir(xd)) if f.lower().endswith(".bik")]
    for f in sorted(os.listdir(pd)):
        if f.upper().endswith(".FMV") and (a.all_ps2 or f[:-4].upper() in PS2_ONLY):
            sub = "ps2" if a.all_ps2 and f[:-4].upper() not in PS2_ONLY else ""
            jobs.append((os.path.join(pd, f), os.path.join(a.o, sub, f[:-4].lower() + ".mp4")))
    if a.only:
        want = {n.lower() for n in a.only}
        jobs = [j for j in jobs if os.path.basename(j[1])[:-4] in want]
    err = 0
    for src, dst in jobs:
        try:
            convert(ff, src, dst)
            print("%s -> %s (%.1f MB)" % (os.path.basename(src), dst, os.path.getsize(dst) / 1e6))
        except Exception as e:
            err += 1
            print("ERROR %s: %s" % (os.path.basename(src), e))
    print("== %d videos, %d errors" % (len(jobs) - err, err))


if __name__ == "__main__":
    main()
