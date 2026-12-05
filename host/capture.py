"""Record the UART stream from the board and check it against the PC detector.

    python host/capture.py record --port /dev/ttyACM0 --seconds 120 --out data/run1
    python host/capture.py check data/run1

`record` writes <out>_samples.csv (n, raw, lead_off) and <out>_beats.csv
(n, r, bpm) from what the board sends. `check` runs the same C detector on
the recorded raw samples on the PC and compares its beats with the beats the
board reported. They should be identical, because it is the same code on the
same input. Any difference means a problem in the firmware around the
detector (missed samples, wrong reset on lead-off, ...).
"""
import argparse
import csv
import sys
import time
from pathlib import Path

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parent))
from ecgtools import detector  # noqa: E402


def record(port, baud, seconds, out):
    import serial  # pyserial, only needed for recording

    out = Path(out)
    out.parent.mkdir(parents=True, exist_ok=True)
    samples, beats, notes = [], [], []
    bad = 0
    with serial.Serial(port, baud, timeout=1) as ser:
        ser.reset_input_buffer()
        ser.readline()  # first line is usually cut off
        end = time.monotonic() + seconds
        while time.monotonic() < end:
            line = ser.readline().decode("ascii", errors="replace").strip()
            if not line:
                continue
            if line.startswith("#"):
                notes.append(line)
                print(line)
                continue
            parts = line.split(",")
            try:
                if parts[0] == "b" and len(parts) == 4:
                    beats.append([int(p) for p in parts[1:]])
                    print(f"beat at {beats[-1][1] / 200:.2f} s, {beats[-1][2]} bpm")
                elif len(parts) == 3:
                    samples.append([int(p) for p in parts])
                else:
                    bad += 1
            except ValueError:
                bad += 1

    with open(f"{out}_samples.csv", "w", newline="") as f:
        w = csv.writer(f)
        w.writerow(["n", "raw", "lead_off"])
        w.writerows(samples)
    with open(f"{out}_beats.csv", "w", newline="") as f:
        w = csv.writer(f)
        w.writerow(["n", "r", "bpm"])
        w.writerows(beats)

    n = np.array([s[0] for s in samples])
    gaps = int(np.sum(np.diff(n) != 1)) if len(n) > 1 else 0
    print(f"{len(samples)} samples, {len(beats)} beats, {bad} bad lines, {gaps} gaps in the sample counter")
    for note in notes[-1:]:
        print("last status:", note)


def check(prefix):
    s = np.loadtxt(f"{prefix}_samples.csv", delimiter=",", skiprows=1, dtype=np.int64, ndmin=2)
    b = np.loadtxt(f"{prefix}_beats.csv", delimiter=",", skiprows=1, dtype=np.int64, ndmin=2)
    n, raw, off = s[:, 0], s[:, 1], s[:, 2]

    if np.any(np.diff(n) != 1):
        print("the sample counter has gaps (UART lines lost), comparing anyway")
    if np.any(off):
        print("lead-off in the recording; only the part after the last lead-off is compared")
        start = int(np.nonzero(off)[0][-1]) + 1
    else:
        start = 0

    # the board resets the detector when the leads come back, so start at the same sample
    pc_r, pc_bpm = detector.detect(raw[start:])
    pc_r = pc_r + n[start]
    board_r = b[:, 1][b[:, 1] >= n[start]] if len(b) else np.array([], np.int64)
    board_bpm = b[:, 2][b[:, 1] >= n[start]] if len(b) else np.array([], np.int64)

    k = min(len(pc_r), len(board_r))
    same = len(pc_r) == len(board_r) and np.array_equal(pc_r, board_r) and np.array_equal(pc_bpm, board_bpm)
    print(f"board: {len(board_r)} beats, PC: {len(pc_r)} beats")
    if same:
        print("identical beat positions and heart rate values")
        return 0
    diff = np.nonzero(pc_r[:k] != board_r[:k])[0]
    if len(diff):
        i = diff[0]
        print(f"first difference at beat {i}: board r={board_r[i]}, PC r={pc_r[i]}")
    return 1


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)
    r = sub.add_parser("record")
    r.add_argument("--port", required=True)
    r.add_argument("--baud", type=int, default=115200)
    r.add_argument("--seconds", type=float, default=60)
    r.add_argument("--out", required=True)
    c = sub.add_parser("check")
    c.add_argument("prefix")
    a = ap.parse_args()
    if a.cmd == "record":
        record(a.port, a.baud, a.seconds, a.out)
    else:
        sys.exit(check(a.prefix))


if __name__ == "__main__":
    main()
