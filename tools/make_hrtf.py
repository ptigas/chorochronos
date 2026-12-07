#!/usr/bin/env python3
"""
Build an .arshrtf file (the plugin's HRTF format) from
  * the MIT KEMAR "compact" set (default; mirrored to a full sphere), or
  * any SOFA file (SimpleFreeFieldHRIR), e.g. your personal HRTF from Genelec Aural ID,
    the SADIE II / ARI / CIPIC databases, ...  (needs: pip install h5py)

Format (little endian):
  b"ARSH" | int32 version=1 | float32 samplerate | int32 ndirs | int32 length
  ndirs x [ float32 az_deg (+ = right), float32 el_deg, float32 L[length], float32 R[length] ]

usage:
  python make_hrtf.py kemar  <kemar_compact_dir> out.arshrtf
  python make_hrtf.py sofa   <file.sofa>          out.arshrtf  [--length 256]
"""
import glob
import os
import re
import struct
import sys

import numpy as np


def write(path, fs, dirs):
    length = max(len(d[2]) for d in dirs)
    with open(path, "wb") as f:
        f.write(b"ARSH" + struct.pack("<ifii", 1, float(fs), len(dirs), length))
        for az, el, L, R in dirs:
            L = np.pad(np.asarray(L, np.float32), (0, length - len(L)))
            R = np.pad(np.asarray(R, np.float32), (0, length - len(R)))
            f.write(struct.pack("<ff", az, el) + L.tobytes() + R.tobytes())
    print(f"wrote {path}: {len(dirs)} directions, {length} taps @ {fs} Hz")


def kemar(src_dir, out):
    from scipy.io import wavfile
    dirs = []
    for fn in glob.glob(os.path.join(src_dir, "elev*", "H*e*a.wav")):
        m = re.match(r"H(-?\d+)e(\d+)a\.wav", os.path.basename(fn))
        el, az = float(m.group(1)), float(m.group(2))
        fs, d = wavfile.read(fn)
        d = d.astype(np.float32) / 32768.0
        L, R = d[:, 0], d[:, 1]
        dirs.append((az, el, L, R))                       # source on the right (az >= 0)
        if 0 < az < 180:
            dirs.append((-az, el, R, L))                  # mirror: source on the left
    write(out, fs, dirs)


def sofa(path, out, length=256):
    import h5py
    with h5py.File(path, "r") as f:
        ir = np.array(f["Data.IR"])                        # (M, R=2, N)
        fs = float(np.array(f["Data.SamplingRate"]).ravel()[0])
        pos = np.array(f["SourcePosition"])               # (M, 3) az (deg, + = left, CCW), el, r
    dirs = []
    for m in range(ir.shape[0]):
        az_ccw, el = float(pos[m, 0]), float(pos[m, 1])
        az = -(((az_ccw + 180) % 360) - 180)               # SOFA is CCW (left +); ours is right +
        dirs.append((az, el, ir[m, 0, :length], ir[m, 1, :length]))
    write(out, fs, dirs)


if __name__ == "__main__":
    if len(sys.argv) < 4:
        sys.exit(__doc__)
    kind, src, out = sys.argv[1:4]
    if kind == "kemar":
        kemar(src, out)
    elif kind == "sofa":
        n = int(sys.argv[sys.argv.index("--length") + 1]) if "--length" in sys.argv else 256
        sofa(src, out, n)
    else:
        sys.exit(__doc__)
