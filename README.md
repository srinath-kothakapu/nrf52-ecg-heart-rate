# nRF52 ECG heart rate monitor

[![ci](https://github.com/srinath-kothakapu/nrf52-ecg-heart-rate/actions/workflows/ci.yml/badge.svg)](https://github.com/srinath-kothakapu/nrf52-ecg-heart-rate/actions/workflows/ci.yml)

A single-lead ECG on an nRF52840 DK. An AD8232 module does the analog part,
the SAADC samples it at 200 Hz, a QRS detector in C finds every heartbeat and
the heart rate goes out over Bluetooth LE with the standard Heart Rate
Service, so a phone app like nRF Connect can show it.

I had only used STM32 boards before and wanted to learn the Nordic side
(Zephyr, SAADC, BLE). And I wanted to know how well a simple detector really
works, so most of the work went into testing it: the detector is plain C
without any Zephyr code, and the same files run on the PC against a real
annotated ECG recording and against synthetic signals with noise.

**Status:** the detector is tested on the PC (results below) and the firmware
builds in CI (about 106 KB flash and 28 KB RAM, most of it the Bluetooth stack). I have not run it on a board with electrodes yet, so there are
no measurements from real hardware here. The tests that still need the board
are listed in [docs/requirements.md](docs/requirements.md).

```text
electrodes -> AD8232 -> SAADC (P0.03) -> qrs_process() -> hr_beat() -> BLE Heart Rate Service
                 |        200 Hz          lib/ecg           median       (1 per second)
                 +-> LO+ / LO- (P1.01/P1.02)       |
                     electrode off                 +-> UART: every sample + every beat -> host/capture.py
```

## Results on the PC

From `python host/report.py`, full table in [docs/results.md](docs/results.md).
A beat counts as found if it is within 150 ms of the reference.

| Signal | Beats | Missed | False | R peak error |
|---|---|---|---|---|
| MIT-BIH record 100 (real ECG, 30 min) | 2270 | 1 | 0 | max 5 ms |
| synthetic, 40 to 200 bpm | 1410 | 0 | 0 | max 5 ms |
| synthetic, 72 bpm with wander + 50 Hz + noise | 358 | 0 | 0 | max 10 ms |

On record 100 the heart rate (median of the last 5 RR intervals) is on average
0.33 bpm away from the rate calculated from the annotations.

![Record 100 with detected beats](docs/record100_excerpt.png)

Record 100 is a fairly clean recording, so this is a first check and not a
hard one. The MIT-BIH database has 47 more records with much more noise and
arrhythmias. I want to run all of them next, but they are not in this repo.

## How the detector works

It is the Pan-Tompkins algorithm (1985), which is still the usual starting
point for this:

1. Band-pass 5 to 15 Hz, made of the original integer low-pass and high-pass
   filters for 200 Hz. No floating point, so it is cheap on the M4.
2. Derivative, then square, so the steep QRS slopes stand out.
3. Moving window integration over 150 ms (about one QRS width).
4. Peaks in that signal are compared with an adaptive threshold that follows
   the signal peaks and the noise peaks.

Some details that turned out to matter:

- **Learning phase.** The first 2 s set the starting thresholds, so beats in
  that time are not reported.
- **Power-up offset.** The AD8232 output sits at mid-supply, about 2048 counts.
  My first version started the filters at zero, so the jump to 2048 looked like
  a huge beat, the thresholds came out far too high and the beats of the first
  few seconds were missed in every test. Now the filters start from the first sample's value.
- **T waves.** A peak less than 360 ms after a beat and smaller than half of it
  is taken as a T wave, not a beat.
- **Search-back.** If there was no beat for 1.66 times the average RR interval,
  the biggest peak since the last beat is accepted if it is above half the
  threshold. This finds small beats the normal threshold missed.
- **Lost signal.** After 3 s without a beat the detector learns its thresholds
  again. Otherwise it would stay deaf after a large artifact.
- **R peak position.** The integrated signal peaks later than the R wave, so the
  detector looks back in the band-passed signal for the largest value and
  removes the 21 sample filter delay. On record 100 every R peak is within one
  sample (5 ms) of the annotation.
- **Heart rate.** The median of the last 5 RR intervals, so one missed beat does
  not make the rate jump. At 200 Hz one sample is 5 ms, which limits the
  accuracy at high rates: at 200 bpm the RR interval is only 60 samples.

The detector needs about 2.5 KB of RAM, most of it 5 s of band-passed signal
for the R peak search.

## Hardware

- nRF52840 DK
- AD8232 module (the common red SparkFun-style board) with 3 electrode leads
- disposable gel electrodes

| AD8232 | nRF52840 DK |
|---|---|
| OUTPUT | P0.03 (AIN1, A0 on the Arduino header) |
| LO+ | P1.01 |
| LO- | P1.02 |
| 3.3V | VDD |
| GND | GND |

The pins are set in [firmware/boards/nrf52840dk_nrf52840.overlay](firmware/boards/nrf52840dk_nrf52840.overlay).
The SAADC uses gain 1/6 with the 0.6 V reference, so 0 to 3.6 V covers the
whole AD8232 output.

**Safety.** This is a learning project, not a medical device. The AD8232
module has no isolation. While the electrodes are on someone, the board must
not be connected to anything that is plugged into the mains: power it from a
battery, or from a laptop that runs on its battery with the charger
unplugged.

## Building and flashing

You need a Zephyr workspace. The app has its own `west.yml` that only pulls
the modules it needs:

```bash
git clone https://github.com/srinath-kothakapu/nrf52-ecg-heart-rate.git
cd nrf52-ecg-heart-rate
west init -l firmware
west update -o=--depth=1 -n
west build -b nrf52840dk/nrf52840 firmware -d build/fw
west flash -d build/fw
```

The Zephyr SDK has to be installed (see the Zephyr getting started guide). CI
builds the same thing on every push and keeps the `.hex` as an artifact.

## Using it

Open nRF Connect or nRF Toolbox on the phone and connect to "nRF52 ECG". The
heart rate arrives once per second. LED1 toggles on every beat.

The board also sends every sample over the J-Link virtual COM port (115200
baud): one line `n,raw,lead_off` per sample and one line `b,n,r,bpm` per beat.
`host/capture.py` records that and then checks it:

```bash
pip install -r requirements.txt
python host/capture.py record --port /dev/ttyACM0 --seconds 120 --out data/run1
python host/capture.py check data/run1
```

`check` runs the PC build of the detector on the recorded raw samples and
compares its beats with the ones the board sent. They should be exactly the
same, because it is the same code on the same input. If not, something
around the detector in the firmware is wrong, for example missed samples.

## Tests

```bash
# C unit tests (with address and undefined behaviour sanitizer)
cmake -S tests/c -B build/ctest && cmake --build build/ctest && ctest --test-dir build/ctest

# system tests: the C detector through ctypes on MIT-BIH 100 and synthetic ECG
pip install -r requirements.txt pytest
pytest host/tests

# regenerate docs/results.md and the plots
python host/report.py
```

Each test has an ID that maps to a requirement in
[docs/requirements.md](docs/requirements.md). GitHub Actions runs the unit
tests, the Python tests on Python 3.10 and 3.12, and the firmware build.

The synthetic ECG (`host/ecgtools/synth.py`) is a sum of Gaussian P, Q, R, S
and T waves with a little RR variation. It is useful because the right answer
is known exactly, and I can add baseline wander, 50 Hz and noise on purpose.
It is a test signal and much easier than a real ECG.

## Folders

```text
lib/ecg/          QRS detector and heart rate, plain C99, used by firmware and tests
firmware/         Zephyr app: SAADC sampling, lead-off, BLE Heart Rate Service, UART stream
tests/c/          C unit tests (CMake + CTest)
host/ecgtools/    Python: run the C detector via ctypes, MIT-BIH loader, synthetic ECG, scoring
host/tests/       pytest system tests
host/capture.py   record the board's UART stream and compare it with the PC detector
host/report.py    writes docs/results.md and the plots
data/mitdb/       MIT-BIH record 100 (PhysioNet, ODC-By), see the README there
docs/             requirements, results, plots
```

## Next

- run it on the board and do the HW tests in docs/requirements.md
- all 48 MIT-BIH records, and the noise stress test database
- measure the current consumption and try a lower sample rate or the SAADC in
  continuous mode with EasyDMA instead of one conversion per timer tick

## References

- J. Pan, W. J. Tompkins, "A Real-Time QRS Detection Algorithm", IEEE Trans.
  Biomed. Eng. 32(3), 1985
- P. S. Hamilton, W. J. Tompkins, "Quantitative investigation of QRS detection
  rules using the MIT/BIH arrhythmia database", IEEE Trans. Biomed. Eng. 33(12), 1986
- Analog Devices, AD8232 data sheet
- Bluetooth SIG, Heart Rate Service 1.0
