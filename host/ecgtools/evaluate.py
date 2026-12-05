"""Compare detected beats with reference beats.

A detection counts as correct if it is within 150 ms of a reference beat,
which is the usual tolerance for QRS detectors (ANSI/AAMI EC57). Every
reference beat can be matched only once.
"""
from dataclasses import dataclass

import numpy as np

FS = 200
TOL = int(0.150 * FS)


@dataclass
class Score:
    tp: int
    fn: int
    fp: int
    offsets: np.ndarray  # detection minus reference, in samples, for the matched beats

    @property
    def sensitivity(self):
        return self.tp / (self.tp + self.fn) if self.tp + self.fn else float("nan")

    @property
    def ppv(self):
        return self.tp / (self.tp + self.fp) if self.tp + self.fp else float("nan")


def match(ref, det, tol=TOL):
    ref = np.asarray(ref)
    det = np.asarray(det)
    used = np.zeros(len(ref), bool)
    offsets = []
    fp = 0
    for d in det:
        i = np.searchsorted(ref, d)
        best = None
        for j in (i - 1, i):
            if 0 <= j < len(ref) and not used[j] and abs(int(ref[j]) - int(d)) <= tol:
                if best is None or abs(int(ref[j]) - int(d)) < abs(int(ref[best]) - int(d)):
                    best = j
        if best is None:
            fp += 1
        else:
            used[best] = True
            offsets.append(int(d) - int(ref[best]))
    tp = int(used.sum())
    return Score(tp=tp, fn=len(ref) - tp, fp=fp, offsets=np.array(offsets))


def reference_bpm(ref, at, n=5):
    """Median-of-5-RR heart rate from the reference beats, at each time in `at`."""
    ref = np.asarray(ref)
    out = np.full(len(at), np.nan)
    for k, t in enumerate(at):
        i = np.searchsorted(ref, t, side="right")
        if i >= n + 1:
            rr = np.diff(ref[i - n - 1:i])
            out[k] = 60.0 * FS / np.median(rr)
    return out
