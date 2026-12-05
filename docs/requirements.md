# Requirements and tests

What the project should do, and which test checks it. UT = C unit test
(`tests/c`), ST = system test in Python on the C code (`host/tests`), HW = test
on the real board, still to do.

## Checked on the PC (runs in CI)

| ID | Requirement | Test | Status |
|---|---|---|---|
| REQ-01 | The low-pass filter keeps DC (gain 1) and delays the signal by 5 samples. | UT-01 | pass |
| REQ-02 | The high-pass filter removes DC and 0.5 Hz baseline wander (gain < 0.1) and passes the QRS band at 10 Hz (gain 0.8 to 1.3). | UT-02 | pass |
| REQ-03 | Every QRS gives exactly one beat, and the R peak is reported within 10 ms of the real one. | UT-03, ST-02 | pass |
| REQ-04 | A flat line (electrodes off, AD8232 output at mid-supply) gives no beats. | UT-04 | pass |
| REQ-05 | Two peaks less than 200 ms apart count as one beat. | UT-05 | pass |
| REQ-06 | The heart rate is the median of the last 5 RR intervals and is only given after 3 RR intervals. One missed beat does not change it. | UT-06, UT-07 | pass |
| REQ-07 | RR intervals outside 30 to 222 bpm are not used for the heart rate. | UT-08 | pass |
| REQ-08 | After 3 s without a beat the detector learns its thresholds again, so it recovers when the signal gets much smaller. | UT-09 | pass |
| REQ-09 | Sensitivity and positive predictivity of at least 99.5 % on MIT-BIH record 100. | ST-01 | pass (99.96 % / 100 %) |
| REQ-10 | The heart rate is within 5 % (at least 2 bpm) of the reference for 99 % of beats, on record 100 and from 40 to 200 bpm. | ST-03, ST-04 | pass |
| REQ-11 | At least 99 % sensitivity and PPV with 1 mV baseline wander, 0.5 mV of 50 Hz and 0.2 mV RMS noise. | ST-05 | pass |
| REQ-12 | Works for R waves from 0.24 mV to 3.6 mV without a gain setting. | ST-06 | pass |
| REQ-13 | The AD8232 offset at power-up does not cost any beats. | ST-07 | pass |
| REQ-14 | `capture.py check` finds any difference between the beats from the board and the PC detector. | ST-08 | pass |
| REQ-15 | The firmware builds for the nRF52840 DK with Zephyr. | CI job `firmware` | pass in CI |

## Needs the board (not done yet)

| ID | Requirement | How I want to test it | Status |
|---|---|---|---|
| HW-01 | The SAADC is sampled at 200 Hz without missed timer ticks. | 10 min recording, status line must show `missed=0`; check the sample counter for gaps. | open |
| HW-02 | The board finds exactly the same beats as the PC detector on the same samples. | `capture.py record`, then `capture.py check`. | open |
| HW-03 | The heart rate in nRF Connect matches a reference. | Compare with a chest strap or pulse oximeter at rest and after stairs. | open |
| HW-04 | No heart rate is sent while an electrode is off, and detection starts again when it is back. | Pull one electrode during a recording. | open |
| HW-05 | Processing one sample takes much less than the 5 ms sample period. | Toggle a GPIO around `qrs_process()` and measure it with the scope. | open |
