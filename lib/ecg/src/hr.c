#include <string.h>
#include "hr.h"

void hr_init(struct hr_est *h)
{
	memset(h, 0, sizeof(*h));
}

uint16_t hr_bpm(const struct hr_est *h)
{
	uint16_t s[HR_RR_N];
	uint32_t med;

	if (h->n < HR_MIN_VALID) {
		return 0;
	}

	/* insertion sort, at most 5 values */
	memcpy(s, h->rr, sizeof(s));
	for (int i = 1; i < h->n; i++) {
		uint16_t v = s[i];
		int j = i - 1;

		while (j >= 0 && s[j] > v) {
			s[j + 1] = s[j];
			j--;
		}
		s[j + 1] = v;
	}

	if (h->n % 2) {
		med = s[h->n / 2];
	} else {
		med = (s[h->n / 2 - 1] + s[h->n / 2] + 1) / 2;
	}
	return (uint16_t)((60u * HR_FS_HZ + med / 2) / med);
}

uint16_t hr_beat(struct hr_est *h, uint32_t r)
{
	if (h->have_last && r > h->last_r) {
		uint32_t rr = r - h->last_r;

		/* RR outside 30..222 bpm is a detection error or a gap, not a heart rate */
		if (rr >= HR_MIN_RR && rr <= HR_MAX_RR) {
			h->rr[h->i] = (uint16_t)rr;
			h->i = (h->i + 1) % HR_RR_N;
			if (h->n < HR_RR_N) {
				h->n++;
			}
		}
	}
	h->have_last = true;
	h->last_r = r;
	return hr_bpm(h);
}
