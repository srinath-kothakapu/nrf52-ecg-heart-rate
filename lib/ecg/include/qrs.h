/*
 * QRS detector for a single ECG lead sampled at 200 Hz.
 *
 * Based on the Pan-Tompkins algorithm (1985): band-pass, derivative,
 * squaring, moving window integration and adaptive thresholds with
 * search-back. Integer only, no malloc, so the same file builds for the
 * nRF52 and for the PC tests.
 */
#ifndef QRS_H
#define QRS_H

#include <stdint.h>
#include <stdbool.h>

#define QRS_FS_HZ 200

/* Pan-Tompkins filter lengths at 200 Hz */
#define QRS_LP_LEN   12   /* low-pass, delay 5 samples */
#define QRS_HP_LEN   32   /* high-pass, delay 16 samples */
#define QRS_MWI_LEN  30   /* 150 ms integration window */
#define QRS_BP_RING  1024 /* band-passed history used to find the R peak (5 s) */

/* delay from the input to the band-passed signal (low-pass 5 + high-pass 16) */
#define QRS_BP_DELAY 21

/* timing in samples */
#define QRS_REFRACTORY   40   /* 200 ms: two beats can't be closer */
#define QRS_TWAVE_WIN    72   /* 360 ms: a peak this soon may be a T wave */
#define QRS_LEARN        400  /* 2 s to set the first thresholds */
#define QRS_RR_HIST      8

struct qrs_det {
	uint32_t n;                     /* samples processed */

	/* low-pass */
	int32_t lp_x[QRS_LP_LEN];
	int32_t lp_y1, lp_y2;
	uint8_t lp_i;

	/* high-pass */
	int32_t hp_x[QRS_HP_LEN];
	int32_t hp_y;
	uint8_t hp_i;

	/* derivative */
	int32_t d_x[4];

	/* moving window integration */
	uint32_t mwi_buf[QRS_MWI_LEN];
	uint32_t mwi_sum;
	uint8_t mwi_i;
	uint32_t mwi_prev2, mwi_prev1;

	/* band-passed history for R peak location */
	int16_t bp_ring[QRS_BP_RING];

	/* peak picking: largest local maximum in a 200 ms window */
	bool pend;
	uint32_t pend_val;
	uint32_t pend_idx;              /* sample index of the MWI peak */

	/* thresholds */
	uint32_t learn_until;            /* learning phase ends at this sample */
	uint32_t learn_max;
	uint64_t learn_sum;
	uint32_t spki, npki;

	/* last accepted QRS */
	bool have_qrs;
	uint32_t last_qrs_mwi;          /* MWI peak index of the last QRS */
	uint32_t last_qrs_val;

	/* RR history (MWI peak to MWI peak) for search-back */
	uint16_t rr[QRS_RR_HIST];
	uint8_t rr_n, rr_i;

	/* best noise peak since the last QRS, used for search-back */
	bool sb_have;
	uint32_t sb_val, sb_idx;
};

void qrs_init(struct qrs_det *d);

/*
 * Feed one raw sample. Returns true when a beat has been confirmed.
 * *r_index is then the index of the R peak in the input sample stream
 * (0 = first sample given to qrs_process). A beat is confirmed about
 * 300 to 400 ms after the R peak because of the filter delays and the
 * peak window.
 */
bool qrs_process(struct qrs_det *d, int16_t x, uint32_t *r_index);

/* the filter stages on their own, used by the unit tests */
int32_t qrs_lowpass(struct qrs_det *d, int32_t x);
int32_t qrs_highpass(struct qrs_det *d, int32_t x);

#endif
