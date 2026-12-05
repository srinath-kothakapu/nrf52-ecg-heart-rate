"""Load an MIT-BIH record and bring it to 200 Hz, the rate the firmware uses."""
import warnings
from pathlib import Path

import numpy as np
import wfdb
from scipy.signal import resample_poly

ROOT = Path(__file__).resolve().parents[2]
DATA = ROOT / "data" / "mitdb"

# annotation symbols that mark a heartbeat (all others are rhythm or signal notes)
BEATS = set("NLRBAaJSVrFejnE/fQ?")



def _quiet(f, *a, **kw):
    # wfdb 6 marks rdrecord/rdann as deprecated but they still work the same way
    with warnings.catch_warnings():
        warnings.simplefilter("ignore", DeprecationWarning)
        return f(*a, **kw)


def load(record="100", channel=0):
    """Returns (x, beats): the signal in ADC counts at 200 Hz and the reference
    beat positions as sample indices at 200 Hz."""
    path = str(DATA / record)
    rec = _quiet(wfdb.rdrecord, path, physical=False)
    ann = _quiet(wfdb.rdann, path, "atr")
    fs = rec.fs
    raw = rec.d_signal[:, channel].astype(float)
    x = resample_poly(raw - raw.mean(), 5, 9) if fs == 360 else raw - raw.mean()
    scale = 200.0 / fs
    beats = np.array([round(s * scale) for s, sym in zip(ann.sample, ann.symbol) if sym in BEATS])
    return x, beats
