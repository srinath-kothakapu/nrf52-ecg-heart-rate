"""Synthetic ECG with known beat positions, for testing what record 100 doesn't
cover: very slow and very fast heart rates, baseline wander, 50 Hz hum and noise.

Each beat is a sum of Gaussian waves (P, Q, R, S, T), roughly like the model
in McSharry et al. 2003, but placed directly in time instead of solving the ODE.
It is a test signal, not a physiological model.

The output is in SAADC counts the way the firmware sees it: AD8232 gain 100,
SAADC gain 1/6 with the 0.6 V reference, 12 bit, so 1 mV at the electrodes is
about 114 counts, on top of the AD8232 mid-supply offset (about 2048 counts).
"""
import numpy as np

FS = 200
COUNTS_PER_MV = 100 * 4096 / 3600  # 100 mV out per mV in, 3.6 V full scale
OFFSET = 2048

# (time from R in s, amplitude in mV, width in s)
WAVES = [(-0.20, 0.15, 0.025),   # P
         (-0.03, -0.12, 0.010),  # Q
         (0.00, 1.20, 0.012),    # R
         (0.03, -0.25, 0.010),   # S
         (0.25, 0.30, 0.050)]    # T


def ecg(seconds, bpm, rr_jitter=0.03, wander_mv=0.0, mains_mv=0.0, noise_mv=0.0,
        amp=1.0, seed=0):
    """Returns (x, beats): int16 SAADC counts and the R peak sample indices."""
    rng = np.random.default_rng(seed)
    n = int(seconds * FS)
    t = np.arange(n) / FS
    mv = np.zeros(n)

    # T wave moves closer at high rates (QT gets shorter)
    rr0 = 60.0 / bpm
    qt_scale = np.sqrt(rr0)

    beats = []
    tr = 0.5
    while tr < seconds - 0.5:
        beats.append(int(round(tr * FS)))
        for dt, a, w in WAVES:
            if dt > 0.1:
                dt *= qt_scale
            mv += amp * a * np.exp(-0.5 * ((t - tr - dt) / w) ** 2)
        tr += rr0 * (1 + rr_jitter * rng.standard_normal())

    mv += wander_mv * np.sin(2 * np.pi * 0.3 * t + rng.uniform(0, 2 * np.pi))
    mv += mains_mv * np.sin(2 * np.pi * 50 * t)
    mv += noise_mv * rng.standard_normal(n)

    x = OFFSET + mv * COUNTS_PER_MV
    return np.clip(np.round(x), 0, 4095).astype(np.int16), np.array(beats)
