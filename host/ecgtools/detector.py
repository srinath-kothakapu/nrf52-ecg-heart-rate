"""Runs the C detector from lib/ecg through ctypes.

The shared library is built with the system C compiler the first time it is
needed, so the Python tests always use the same source files as the firmware.
"""
import ctypes
import os
import subprocess
from pathlib import Path

import numpy as np

ROOT = Path(__file__).resolve().parents[2]
LIB_SRC = [ROOT / "lib/ecg/src/qrs.c", ROOT / "lib/ecg/src/hr.c", Path(__file__).with_name("batch.c")]
BUILD = ROOT / "build" / "host"
SO = BUILD / "libecg.so"

_lib = None


def _build():
    BUILD.mkdir(parents=True, exist_ok=True)
    cc = os.environ.get("CC", "cc")
    cmd = [cc, "-O2", "-std=c99", "-Wall", "-Wextra", "-Werror", "-shared", "-fPIC",
           "-I", str(ROOT / "lib/ecg/include"), "-o", str(SO)] + [str(s) for s in LIB_SRC]
    subprocess.run(cmd, check=True)


def _load():
    global _lib
    if _lib is None:
        newest_src = max(s.stat().st_mtime for s in LIB_SRC + list((ROOT / "lib/ecg/include").glob("*.h")))
        if not SO.exists() or SO.stat().st_mtime < newest_src:
            _build()
        _lib = ctypes.CDLL(str(SO))
        _lib.ecg_run.restype = ctypes.c_uint32
        _lib.ecg_run.argtypes = [
            np.ctypeslib.ndpointer(np.int16, flags="C"), ctypes.c_uint32,
            np.ctypeslib.ndpointer(np.uint32, flags="C"),
            np.ctypeslib.ndpointer(np.uint16, flags="C"), ctypes.c_uint32,
        ]
    return _lib


def detect(x):
    """Run the detector over int16 samples at 200 Hz.

    Returns (r_peaks, bpm): sample indices of the detected R peaks and the
    heart rate the firmware would report after each beat (0 = not ready).
    """
    x = np.ascontiguousarray(np.clip(np.round(x), -32768, 32767).astype(np.int16))
    max_beats = len(x) // 40 + 1
    beats = np.zeros(max_beats, np.uint32)
    bpm = np.zeros(max_beats, np.uint16)
    n = _load().ecg_run(x, len(x), beats, bpm, max_beats)
    return beats[:n].astype(np.int64), bpm[:n].astype(np.int64)
