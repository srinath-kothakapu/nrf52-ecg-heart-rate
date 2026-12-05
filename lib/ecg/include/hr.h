/*
 * Heart rate from R peak positions: median of the last 5 RR intervals.
 * The median keeps one missed or one extra beat from moving the value.
 */
#ifndef HR_H
#define HR_H

#include <stdint.h>
#include <stdbool.h>

#define HR_FS_HZ    200
#define HR_RR_N     5
#define HR_MIN_RR   54   /* 270 ms = 222 bpm */
#define HR_MAX_RR   400  /* 2 s    =  30 bpm */
#define HR_MIN_VALID 3   /* RR intervals needed before a value is given */

struct hr_est {
	bool have_last;
	uint32_t last_r;
	uint16_t rr[HR_RR_N];
	uint8_t n, i;
};

void hr_init(struct hr_est *h);

/* add a beat at sample index r; returns the heart rate in bpm or 0 if not ready */
uint16_t hr_beat(struct hr_est *h, uint32_t r);

/* current value without adding a beat; 0 if not ready */
uint16_t hr_bpm(const struct hr_est *h);

#endif
