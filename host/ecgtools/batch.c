/*
 * PC-only glue so Python can run the firmware's detector over a whole
 * recording in one call (ctypes). The detector code itself is not changed.
 */
#include <stdint.h>
#include "qrs.h"
#include "hr.h"

/* returns the number of beats written to beats[] (R peak sample indices) */
uint32_t ecg_run(const int16_t *x, uint32_t n, uint32_t *beats, uint16_t *bpm,
		 uint32_t max_beats)
{
	struct qrs_det d;
	struct hr_est h;
	uint32_t nb = 0;

	qrs_init(&d);
	hr_init(&h);
	for (uint32_t i = 0; i < n; i++) {
		uint32_t r;

		if (qrs_process(&d, x[i], &r) && nb < max_beats) {
			beats[nb] = r;
			bpm[nb] = hr_beat(&h, r);
			nb++;
		}
	}
	return nb;
}

uint32_t ecg_state_size(void)
{
	return sizeof(struct qrs_det) + sizeof(struct hr_est);
}
