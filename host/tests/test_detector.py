"""System-level tests of the C detector (same source files as the firmware),
run over a real annotated recording and over synthetic signals.

The test IDs match docs/requirements.md.
"""
import numpy as np
import pytest

from ecgtools import detector, evaluate, mitdb, synth

LEARN = 400  # first 2 s are used to set the thresholds, see qrs.h


def score(x, ref):
    det, bpm = detector.detect(x)
    return evaluate.match(ref[ref > LEARN], det[det > LEARN]), det, bpm


def hr_ok_fraction(det, bpm, ref):
    """Share of reported values within 5 % (at least 2 bpm) of the reference."""
    ok = bpm > 0
    r = evaluate.reference_bpm(ref, det[ok])
    m = ~np.isnan(r)
    err = np.abs(bpm[ok][m] - r[m])
    return np.mean(err <= np.maximum(2.0, 0.05 * r[m])), m.sum()


@pytest.fixture(scope="module")
def rec100():
    x, ref = mitdb.load("100")
    s, det, bpm = score(x, ref)
    return x, ref, s, det, bpm


def test_st01_mitdb_100_detection(rec100):
    """ST-01: sensitivity and positive predictivity >= 99.5 % on MIT-BIH record 100."""
    _, _, s, _, _ = rec100
    assert s.tp > 2200
    assert s.sensitivity >= 0.995
    assert s.ppv >= 0.995


def test_st02_r_peak_position(rec100):
    """ST-02: the reported R peak is within 10 ms of the annotation for >= 99 % of beats."""
    _, _, s, _, _ = rec100
    assert np.mean(np.abs(s.offsets) <= 2) >= 0.99


def test_st03_heart_rate_mitdb(rec100):
    """ST-03: heart rate within 5 % (min 2 bpm) of the reference for >= 99 % of beats."""
    _, ref, _, det, bpm = rec100
    frac, n = hr_ok_fraction(det, bpm, ref)
    assert n > 2000
    assert frac >= 0.99


@pytest.mark.parametrize("bpm", [40, 60, 100, 140, 180, 200])
def test_st04_heart_rate_range(bpm):
    """ST-04: every beat found and the heart rate correct from 40 to 200 bpm."""
    x, ref = synth.ecg(120, bpm=bpm, seed=bpm)
    s, det, out = score(x, ref)
    assert s.fn == 0 and s.fp == 0
    frac, _ = hr_ok_fraction(det, out, ref)
    assert frac >= 0.99


@pytest.mark.parametrize("kw", [
    dict(wander_mv=1.0),
    dict(mains_mv=0.5),
    dict(noise_mv=0.2),
    dict(wander_mv=1.0, mains_mv=0.5, noise_mv=0.2),
], ids=["wander", "mains", "noise", "all"])
def test_st05_disturbances(kw):
    """ST-05: >= 99 % sensitivity and PPV with baseline wander, 50 Hz and noise."""
    x, ref = synth.ecg(300, bpm=72, seed=7, **kw)
    s, _, _ = score(x, ref)
    assert s.sensitivity >= 0.99
    assert s.ppv >= 0.99


@pytest.mark.parametrize("amp", [0.2, 0.5, 1.0, 3.0])
def test_st06_amplitude(amp):
    """ST-06: works for R waves from 0.24 mV to 3.6 mV without any gain setting."""
    x, ref = synth.ecg(120, bpm=72, amp=amp, seed=11)
    s, _, _ = score(x, ref)
    assert s.fn == 0 and s.fp == 0


def test_st07_offset_at_power_up():
    """ST-07: the AD8232 mid-supply offset at power-up does not cost any beats."""
    x, ref = synth.ecg(30, bpm=72, seed=5)
    assert abs(int(x[0]) - synth.OFFSET) < 50
    s, _, _ = score(x, ref)
    assert s.fn == 0


def test_st08_capture_check(tmp_path):
    """ST-08: capture.py check agrees with a board that behaves like the firmware
    (lead-off at the start, detector reset when the leads come back) and
    notices a single wrong beat."""
    import capture

    x, _ = synth.ecg(60, bpm=80, seed=2)
    off = np.zeros(len(x), int)
    off[:300] = 1
    n = np.arange(len(x))
    r, bpm = detector.detect(x[300:])
    beats = np.column_stack([r + 300 + 70, r + 300, bpm])  # n of confirmation is not compared

    prefix = tmp_path / "run"
    np.savetxt(f"{prefix}_samples.csv", np.column_stack([n, x, off]), fmt="%d", delimiter=",",
               header="n,raw,lead_off", comments="")
    np.savetxt(f"{prefix}_beats.csv", beats, fmt="%d", delimiter=",", header="n,r,bpm", comments="")
    assert capture.check(prefix) == 0

    beats[10, 1] += 3
    np.savetxt(f"{prefix}_beats.csv", beats, fmt="%d", delimiter=",", header="n,r,bpm", comments="")
    assert capture.check(prefix) == 1
