/*
 * Unit tests for lib/ecg, built with the PC compiler (see CMakeLists.txt).
 * Kept without a framework on purpose: a failed CHECK prints the line and
 * the test ID, and main() returns non-zero so CTest marks it as failed.
 */
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "qrs.h"
#include "hr.h"

static int failures;
static const char *current;

#define CHECK(cond)                                                          \
	do {                                                                     \
		if (!(cond)) {                                                       \
			printf("FAIL %s line %d: %s\n", current, __LINE__, #cond);        \
			failures++;                                                      \
		}                                                                    \
	} while (0)

#define PI 3.14159265358979

/* simple QRS-like pulse train: 1 mV-ish triangle, 80 ms wide, at 200 Hz */
static int16_t pulse_train(uint32_t n, uint32_t rr, uint32_t first, int16_t offset)
{
	if (n < first) {
		return offset;
	}
	uint32_t k = (n - first) % rr;
	if (k < 8) {
		return (int16_t)(offset + k * 15);
	}
	if (k < 16) {
		return (int16_t)(offset + (16 - k) * 15);
	}
	return offset;
}

/* UT-01: low-pass keeps DC (gain 1) and has its peak response 5 samples late */
static void test_lowpass(void)
{
	struct qrs_det d;
	int32_t y = 0;

	current = "UT-01";
	qrs_init(&d);
	for (int i = 0; i < 100; i++) {
		y = qrs_lowpass(&d, 1000);
	}
	CHECK(y == 1000);

	qrs_init(&d);
	int32_t best = 0;
	int best_i = -1;
	for (int i = 0; i < 30; i++) {
		int32_t v = qrs_lowpass(&d, i == 0 ? 3600 : 0);
		if (v > best) {
			best = v;
			best_i = i;
		}
	}
	CHECK(best_i == 5);
}

/* UT-02: high-pass removes DC and baseline wander (0.5 Hz) but passes the QRS band (10 Hz) */
static int32_t hp_peak(double f)
{
	struct qrs_det d;
	int32_t mx = 0;

	qrs_init(&d);
	for (int i = 0; i < 1600; i++) {
		int32_t v = qrs_highpass(&d, (int32_t)(1000 * sin(2 * PI * f * i / 200.0)));
		if (i > 400 && v > mx) {
			mx = v;
		}
	}
	return mx;
}

static void test_highpass(void)
{
	struct qrs_det d;
	int32_t y = 0;

	current = "UT-02";
	qrs_init(&d);
	for (int i = 0; i < 200; i++) {
		y = qrs_highpass(&d, 2048);
	}
	CHECK(y == 0);
	CHECK(hp_peak(0.5) < 100);                       /* below 0.1 */
	CHECK(hp_peak(10) > 800 && hp_peak(10) < 1300);  /* 0.8 .. 1.3, the filter has some ripple */
}

/* UT-03: a regular pulse train at 75 bpm gives one beat per pulse */
static void test_pulse_train(void)
{
	struct qrs_det d;
	uint32_t rr = 160, beats = 0, r, n_total = 30 * QRS_FS_HZ;
	uint32_t pulses = 0;

	current = "UT-03";
	qrs_init(&d);
	for (uint32_t n = 0; n < n_total; n++) {
		if (qrs_process(&d, pulse_train(n, rr, 100, 2048), &r) && r > QRS_LEARN) {
			beats++;
			/* the pulse peak is at k = 8 */
			uint32_t k = (r + rr - 100 - 8) % rr;
			CHECK(k <= 2 || k >= rr - 2);
		}
	}
	for (uint32_t p = 100; p + 8 < n_total - 100; p += rr) {
		if (p + 8 > QRS_LEARN) {
			pulses++;
		}
	}
	/* the last pulse may not be confirmed before the data ends */
	CHECK(beats == pulses || beats + 1 == pulses);
}

/* UT-04: a flat line (electrodes off, AD8232 at mid-supply) gives no beats */
static void test_flat(void)
{
	struct qrs_det d;
	uint32_t r, beats = 0;

	current = "UT-04";
	qrs_init(&d);
	for (uint32_t n = 0; n < 60 * QRS_FS_HZ; n++) {
		beats += qrs_process(&d, 2048, &r);
	}
	CHECK(beats == 0);
}

/* UT-05: two pulses closer than 200 ms count as one beat (refractory period) */
static void test_refractory(void)
{
	struct qrs_det d;
	uint32_t r, beats = 0;

	current = "UT-05";
	qrs_init(&d);
	for (uint32_t n = 0; n < 20 * QRS_FS_HZ; n++) {
		int16_t x = pulse_train(n, 200, 50, 2048);
		/* second, equal pulse 100 ms after every main pulse */
		x = (int16_t)(x + pulse_train(n, 200, 70, 0));
		if (qrs_process(&d, x, &r) && r > QRS_LEARN && r < 19 * QRS_FS_HZ) {
			beats++;
		}
	}
	/* pulses every 200 samples from 450 to 3650 -> 17 beats */
	CHECK(beats == 17);
}

/* UT-06: heart rate needs 3 RR intervals and gives 60 bpm for RR = 1 s */
static void test_hr_basic(void)
{
	struct hr_est h;

	current = "UT-06";
	hr_init(&h);
	CHECK(hr_beat(&h, 1000) == 0);
	CHECK(hr_beat(&h, 1200) == 0);
	CHECK(hr_beat(&h, 1400) == 0);
	CHECK(hr_beat(&h, 1600) == 60);
	CHECK(hr_bpm(&h) == 60);
}

/* UT-07: one missed beat (double RR) does not move the median */
static void test_hr_outlier(void)
{
	struct hr_est h;
	uint32_t t = 0;

	current = "UT-07";
	hr_init(&h);
	for (int i = 0; i < 5; i++) {
		hr_beat(&h, t);
		t += 150; /* 80 bpm */
	}
	t += 150; /* missed beat: RR = 300 */
	CHECK(hr_beat(&h, t) == 80);
}

/* UT-08: RR outside 30..222 bpm is ignored */
static void test_hr_range(void)
{
	struct hr_est h;

	current = "UT-08";
	hr_init(&h);
	hr_beat(&h, 0);
	hr_beat(&h, 30);   /* 400 bpm: ignored */
	hr_beat(&h, 1000); /* 2.4 s gap: ignored */
	CHECK(hr_bpm(&h) == 0);
	hr_beat(&h, 1100);
	hr_beat(&h, 1200);
	hr_beat(&h, 1300);
	CHECK(hr_bpm(&h) == 120);
}

/* UT-09: after 3 s without beats the detector learns again and finds a much smaller signal */
static void test_relearn(void)
{
	struct qrs_det d;
	uint32_t r, late = 0;

	current = "UT-09";
	qrs_init(&d);
	for (uint32_t n = 0; n < 60 * QRS_FS_HZ; n++) {
		int16_t x;

		if (n < 20 * QRS_FS_HZ) {
			x = pulse_train(n, 160, 100, 2048);
		} else if (n < 25 * QRS_FS_HZ) {
			x = 2048;
		} else {
			/* 10 times smaller than before */
			int16_t big = pulse_train(n, 160, 100, 0);
			x = (int16_t)(2048 + big / 10);
		}
		if (qrs_process(&d, x, &r) && r > 35 * QRS_FS_HZ) {
			late++;
		}
	}
	/* 35 s to about 59.7 s at 160 samples: 30 or 31 beats */
	CHECK(late >= 30);
}

int main(void)
{
	test_lowpass();
	test_highpass();
	test_pulse_train();
	test_flat();
	test_refractory();
	test_hr_basic();
	test_hr_outlier();
	test_hr_range();
	test_relearn();

	if (failures) {
		printf("%d check(s) failed\n", failures);
		return 1;
	}
	printf("all unit tests passed\n");
	return 0;
}
