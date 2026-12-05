#include <string.h>
#include "qrs.h"

#define SQ_MAX      (1u << 22)  /* clamp for the squared derivative */
#define NO_BEAT_MAX (3 * QRS_FS_HZ) /* start learning again after 3 s without a beat */

void qrs_init(struct qrs_det *d)
{
	memset(d, 0, sizeof(*d));
	d->learn_until = QRS_LEARN;
}

/* y(n) = 2y(n-1) - y(n-2) + x(n) - 2x(n-6) + x(n-12), gain 36 */
int32_t qrs_lowpass(struct qrs_det *d, int32_t x)
{
	int32_t x12 = d->lp_x[d->lp_i];
	int32_t x6 = d->lp_x[(d->lp_i + 6) % QRS_LP_LEN];
	int32_t y = 2 * d->lp_y1 - d->lp_y2 + x - 2 * x6 + x12;

	d->lp_x[d->lp_i] = x;
	d->lp_i = (d->lp_i + 1) % QRS_LP_LEN;
	d->lp_y2 = d->lp_y1;
	d->lp_y1 = y;
	return y / 36;
}

/* x(n-16) minus the mean of the last 32 samples */
int32_t qrs_highpass(struct qrs_det *d, int32_t x)
{
	int32_t x32 = d->hp_x[d->hp_i];
	int32_t x16 = d->hp_x[(d->hp_i + 16) % QRS_HP_LEN];

	d->hp_y += x - x32;
	d->hp_x[d->hp_i] = x;
	d->hp_i = (d->hp_i + 1) % QRS_HP_LEN;
	return x16 - d->hp_y / QRS_HP_LEN;
}

/* (2x(n) + x(n-1) - x(n-3) - 2x(n-4)) / 4 */
static int32_t derivative(struct qrs_det *d, int32_t x)
{
	int32_t y = (2 * x + d->d_x[0] - d->d_x[2] - 2 * d->d_x[3]) / 4;

	d->d_x[3] = d->d_x[2];
	d->d_x[2] = d->d_x[1];
	d->d_x[1] = d->d_x[0];
	d->d_x[0] = x;
	return y;
}

static uint32_t integrate(struct qrs_det *d, uint32_t sq)
{
	d->mwi_sum += sq - d->mwi_buf[d->mwi_i];
	d->mwi_buf[d->mwi_i] = sq;
	d->mwi_i = (d->mwi_i + 1) % QRS_MWI_LEN;
	return d->mwi_sum / QRS_MWI_LEN;
}

static uint32_t thr1(const struct qrs_det *d)
{
	return d->npki + (d->spki - d->npki) / 4;
}

static uint32_t rr_mean(const struct qrs_det *d)
{
	uint32_t s = 0;

	for (int i = 0; i < d->rr_n; i++) {
		s += d->rr[i];
	}
	return d->rr_n ? s / d->rr_n : 0;
}

static void start_learning(struct qrs_det *d)
{
	d->learn_until = d->n + QRS_LEARN;
	d->learn_max = 0;
	d->learn_sum = 0;
	d->have_qrs = false;
	d->rr_n = 0;
	d->rr_i = 0;
	d->pend = false;
	d->sb_have = false;
}

/*
 * The MWI peak comes later than the R wave. Look back in the band-passed
 * signal for the largest absolute value, then remove the filter delay.
 */
static uint32_t find_r(const struct qrs_det *d, uint32_t mwi_idx)
{
	uint32_t from = mwi_idx > 45 ? mwi_idx - 45 : 0;
	uint32_t to = mwi_idx > 5 ? mwi_idx - 5 : 0;
	uint32_t oldest = d->n >= QRS_BP_RING ? d->n - QRS_BP_RING + 1 : 0;
	uint32_t best = to;
	int32_t best_abs = -1;

	if (from < oldest) {
		from = oldest;
	}
	for (uint32_t k = from; k <= to; k++) {
		int32_t v = d->bp_ring[k % QRS_BP_RING];

		if (v < 0) {
			v = -v;
		}
		if (v > best_abs) {
			best_abs = v;
			best = k;
		}
	}
	return best >= QRS_BP_DELAY ? best - QRS_BP_DELAY : 0;
}

static uint32_t accept(struct qrs_det *d, uint32_t idx, uint32_t val, bool searchback)
{
	if (searchback) {
		d->spki = (val + 3 * d->spki) / 4;
	} else {
		d->spki = (val + 7 * d->spki) / 8;
	}

	if (d->have_qrs) {
		uint32_t rr = idx - d->last_qrs_mwi;

		if (rr > 0xFFFF) {
			rr = 0xFFFF;
		}
		d->rr[d->rr_i] = (uint16_t)rr;
		d->rr_i = (d->rr_i + 1) % QRS_RR_HIST;
		if (d->rr_n < QRS_RR_HIST) {
			d->rr_n++;
		}
	}
	d->have_qrs = true;
	d->last_qrs_mwi = idx;
	d->last_qrs_val = val;
	d->sb_have = false;
	return find_r(d, idx);
}

/* classify a confirmed MWI peak; returns true if it is a QRS */
static bool classify(struct qrs_det *d, uint32_t idx, uint32_t val, uint32_t *r)
{
	uint32_t since = d->have_qrs ? idx - d->last_qrs_mwi : UINT32_MAX;

	if (val > thr1(d)) {
		/* a smaller peak shortly after a beat is most likely the T wave */
		bool t_wave = since < QRS_TWAVE_WIN && val < d->last_qrs_val / 2;

		if (!t_wave) {
			*r = accept(d, idx, val, false);
			return true;
		}
	}

	d->npki = (val + 7 * d->npki) / 8;
	if (since > QRS_TWAVE_WIN && (!d->sb_have || val > d->sb_val)) {
		d->sb_have = true;
		d->sb_val = val;
		d->sb_idx = idx;
	}
	return false;
}

/*
 * Start the filters as if the first sample had always been there. The AD8232
 * output sits at mid-supply (about 2048 counts), and a jump from 0 to 2048 at
 * power-up would look like a huge beat and spoil the learned thresholds.
 */
static void prime(struct qrs_det *d, int32_t x)
{
	for (int i = 0; i < QRS_LP_LEN; i++) {
		d->lp_x[i] = x;
	}
	d->lp_y1 = d->lp_y2 = 36 * x;
	for (int i = 0; i < QRS_HP_LEN; i++) {
		d->hp_x[i] = x;
	}
	d->hp_y = QRS_HP_LEN * x;
}

bool qrs_process(struct qrs_det *d, int16_t x, uint32_t *r_index)
{
	int32_t bp;
	int32_t dv;
	uint32_t sq;
	uint32_t m;
	bool beat = false;

	if (d->n == 0) {
		prime(d, x);
	}

	bp = qrs_highpass(d, qrs_lowpass(d, x));
	dv = derivative(d, bp);
	sq = (uint32_t)(dv * dv);

	if (sq > SQ_MAX) {
		sq = SQ_MAX;
	}
	m = integrate(d, sq);

	if (bp > INT16_MAX) {
		bp = INT16_MAX;
	} else if (bp < INT16_MIN) {
		bp = INT16_MIN;
	}
	d->bp_ring[d->n % QRS_BP_RING] = (int16_t)bp;

	if (d->n < d->learn_until) {
		if (m > d->learn_max) {
			d->learn_max = m;
		}
		d->learn_sum += m;
		if (d->n + 1 == d->learn_until) {
			d->spki = d->learn_max / 2;
			d->npki = (uint32_t)(d->learn_sum / QRS_LEARN) / 2;
		}
		goto out;
	}

	/* search-back: no beat for 1.66 RR, take the best noise peak above THR2 */
	if (d->have_qrs && d->sb_have && !d->pend && d->rr_n > 0) {
		uint32_t limit = rr_mean(d) * 166 / 100;

		if (d->n - d->last_qrs_mwi > limit + QRS_REFRACTORY &&
		    d->sb_val > thr1(d) / 2) {
			*r_index = accept(d, d->sb_idx, d->sb_val, true);
			beat = true;
			goto out;
		}
	}

	/* a pending peak is confirmed when nothing bigger came for 200 ms */
	if (d->pend && d->n - d->pend_idx > QRS_REFRACTORY) {
		d->pend = false;
		if (classify(d, d->pend_idx, d->pend_val, r_index)) {
			beat = true;
		}
	}

	/* local maximum of the MWI output at n-1 */
	if (d->mwi_prev1 > 0 && d->mwi_prev1 >= d->mwi_prev2 && d->mwi_prev1 > m) {
		if (!d->pend || d->mwi_prev1 > d->pend_val) {
			d->pend = true;
			d->pend_val = d->mwi_prev1;
			d->pend_idx = d->n - 1;
		}
	}

	/* nothing for 3 s: the thresholds are probably wrong, learn again */
	{
		uint32_t ref = d->have_qrs ? d->last_qrs_mwi : d->learn_until;

		if (!beat && d->n - ref > NO_BEAT_MAX) {
			start_learning(d);
		}
	}

out:
	d->mwi_prev2 = d->mwi_prev1;
	d->mwi_prev1 = m;
	d->n++;
	return beat;
}
