/*
 * nRF52840 DK + AD8232 single-lead ECG.
 *
 * A timer thread samples the AD8232 output with the SAADC at 200 Hz and runs
 * the QRS detector from lib/ecg on every sample. The heart rate goes out over
 * Bluetooth LE with the standard Heart Rate Service, so any HR app (nRF
 * Connect, nRF Toolbox) can show it. Every sample is also sent over the
 * console UART as CSV, so the same data can be checked on the PC.
 */
#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/drivers/adc.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/sys/atomic.h>
#include <zephyr/sys/printk.h>
#include <zephyr/bluetooth/bluetooth.h>
#include <zephyr/bluetooth/conn.h>
#include <zephyr/bluetooth/uuid.h>
#include <zephyr/bluetooth/services/hrs.h>

#include "qrs.h"
#include "hr.h"

#define ZEPHYR_USER DT_PATH(zephyr_user)

static const struct adc_dt_spec ecg_adc = ADC_DT_SPEC_GET_BY_IDX(ZEPHYR_USER, 0);
static const struct gpio_dt_spec lo_plus = GPIO_DT_SPEC_GET_BY_IDX(ZEPHYR_USER, lo_gpios, 0);
static const struct gpio_dt_spec lo_minus = GPIO_DT_SPEC_GET_BY_IDX(ZEPHYR_USER, lo_gpios, 1);
static const struct gpio_dt_spec led = GPIO_DT_SPEC_GET(DT_ALIAS(led0), gpios);

#define SAMPLE_PERIOD_US (1000000 / QRS_FS_HZ)
#define NO_BEAT_TIMEOUT  (3 * QRS_FS_HZ) /* drop the heart rate after 3 s without a beat */

static atomic_t heart_rate;  /* bpm, 0 = no valid value */
static atomic_t leads_off;
static atomic_t missed_ticks;
static atomic_t adc_errors;
static atomic_t stream_dropped;

/* --- sampling ------------------------------------------------------------ */

struct sample_msg {
	uint32_t n;
	int16_t raw;
	uint16_t bpm;     /* only set on the sample where a beat was confirmed */
	uint32_t r;       /* R peak sample index for that beat */
	uint8_t beat;
	uint8_t off;
};

K_MSGQ_DEFINE(stream_q, sizeof(struct sample_msg), 128, 4);
K_TIMER_DEFINE(sample_timer, NULL, NULL);

static struct qrs_det det;
static struct hr_est hr;

static void sample_thread(void *p1, void *p2, void *p3)
{
	int16_t buf;
	struct adc_sequence seq = {
		.buffer = &buf,
		.buffer_size = sizeof(buf),
	};
	uint32_t n = 0;          /* samples since boot */
	uint32_t det_start = 0;  /* sample where the detector was last reset */
	uint32_t last_beat = 0;
	bool was_off = true;

	adc_sequence_init_dt(&ecg_adc, &seq);
	k_timer_start(&sample_timer, K_USEC(SAMPLE_PERIOD_US), K_USEC(SAMPLE_PERIOD_US));

	for (;; n++) {
		uint32_t ticks = k_timer_status_sync(&sample_timer);
		struct sample_msg msg = { .n = n };
		bool off;
		uint32_t r;

		if (ticks > 1) {
			atomic_add(&missed_ticks, ticks - 1);
		}

		off = gpio_pin_get_dt(&lo_plus) == 1 || gpio_pin_get_dt(&lo_minus) == 1;
		if (adc_read_dt(&ecg_adc, &seq) != 0) {
			atomic_inc(&adc_errors);
			buf = 0;
		}
		msg.raw = buf;
		msg.off = off;

		if (off) {
			/* the AD8232 output is meaningless while an electrode is loose */
			atomic_set(&heart_rate, 0);
			was_off = true;
		} else {
			if (was_off) {
				qrs_init(&det);
				hr_init(&hr);
				det_start = n;
				last_beat = n;
				was_off = false;
			}
			if (qrs_process(&det, buf, &r)) {
				uint16_t bpm = hr_beat(&hr, r);

				atomic_set(&heart_rate, bpm);
				gpio_pin_toggle_dt(&led);
				last_beat = n;
				msg.beat = 1;
				msg.bpm = bpm;
				msg.r = det_start + r;
			} else if (n - last_beat > NO_BEAT_TIMEOUT) {
				atomic_set(&heart_rate, 0);
				hr_init(&hr);
				last_beat = n;
			}
		}
		atomic_set(&leads_off, off);

		if (IS_ENABLED(CONFIG_APP_STREAM) && k_msgq_put(&stream_q, &msg, K_NO_WAIT) != 0) {
			atomic_inc(&stream_dropped);
		}
	}
}

/* started from main() once the ADC and GPIOs are set up */
K_THREAD_DEFINE(sampler, 2048, sample_thread, NULL, NULL, NULL, 2, 0, SYS_FOREVER_MS);

/* --- UART stream ---------------------------------------------------------- */

#if defined(CONFIG_APP_STREAM)

/*
 * One line per sample: n,raw,lead_off
 * One line per beat:   b,n,r,bpm
 * Status lines start with '#'. host/capture.py reads this.
 */
static void stream_thread(void *p1, void *p2, void *p3)
{
	struct sample_msg msg;

	printk("# nrf52-ecg fs=%d\n", QRS_FS_HZ);
	for (;;) {
		k_msgq_get(&stream_q, &msg, K_FOREVER);
		printk("%u,%d,%u\n", msg.n, msg.raw, msg.off);
		if (msg.beat) {
			printk("b,%u,%u,%u\n", msg.n, msg.r, msg.bpm);
		}
		if (msg.n % (10 * QRS_FS_HZ) == 0) {
			printk("# missed=%ld adc_err=%ld dropped=%ld\n",
			       atomic_get(&missed_ticks), atomic_get(&adc_errors),
			       atomic_get(&stream_dropped));
		}
	}
}

K_THREAD_DEFINE(streamer, 1024, stream_thread, NULL, NULL, NULL, 10, 0, 0);
#endif

/* --- Bluetooth ------------------------------------------------------------ */

static const struct bt_data ad[] = {
	BT_DATA_BYTES(BT_DATA_FLAGS, (BT_LE_AD_GENERAL | BT_LE_AD_NO_BREDR)),
	BT_DATA_BYTES(BT_DATA_UUID16_ALL, BT_UUID_16_ENCODE(BT_UUID_HRS_VAL)),
};

static const struct bt_data sd[] = {
	BT_DATA(BT_DATA_NAME_COMPLETE, CONFIG_BT_DEVICE_NAME, sizeof(CONFIG_BT_DEVICE_NAME) - 1),
};

static bool notify_on;
static atomic_t restart_adv;

static void connected(struct bt_conn *conn, uint8_t err)
{
	if (err) {
		atomic_set(&restart_adv, 1);
	}
}

static void disconnected(struct bt_conn *conn, uint8_t reason)
{
	atomic_set(&restart_adv, 1);
}

BT_CONN_CB_DEFINE(conn_cb) = {
	.connected = connected,
	.disconnected = disconnected,
};

static void hrs_ntf_changed(bool enabled)
{
	notify_on = enabled;
}

static struct bt_hrs_cb hrs_cb = {
	.ntf_changed = hrs_ntf_changed,
};

static int start_adv(void)
{
	return bt_le_adv_start(BT_LE_ADV_CONN_FAST_1, ad, ARRAY_SIZE(ad), sd, ARRAY_SIZE(sd));
}

int main(void)
{
	int err;

	if (!adc_is_ready_dt(&ecg_adc) || !gpio_is_ready_dt(&lo_plus) ||
	    !gpio_is_ready_dt(&lo_minus) || !gpio_is_ready_dt(&led)) {
		printk("# device not ready\n");
		return 0;
	}
	err = adc_channel_setup_dt(&ecg_adc);
	err |= gpio_pin_configure_dt(&lo_plus, GPIO_INPUT);
	err |= gpio_pin_configure_dt(&lo_minus, GPIO_INPUT);
	err |= gpio_pin_configure_dt(&led, GPIO_OUTPUT_INACTIVE);
	if (err) {
		printk("# setup failed\n");
		return 0;
	}
	k_thread_start(sampler);

	err = bt_enable(NULL);
	if (err) {
		printk("# bt_enable failed (%d)\n", err);
		return 0;
	}
	bt_hrs_cb_register(&hrs_cb);
	if (start_adv()) {
		printk("# advertising failed\n");
	}

	/* the Heart Rate Service is updated once per second, like a chest strap */
	for (;;) {
		k_sleep(K_SECONDS(1));

		if (atomic_cas(&restart_adv, 1, 0)) {
			start_adv();
		}

		uint16_t bpm = (uint16_t)atomic_get(&heart_rate);

		if (notify_on && bpm > 0 && !atomic_get(&leads_off)) {
			bt_hrs_notify(bpm);
		}
	}
	return 0;
}
