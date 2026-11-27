/*
 * WWVB GPIO receiver driver - shared definitions.
 *
 * Signal flow through the source files:
 *
 *   wwvb_signal.c  GPIO edge IRQ -> pulse widths, period check, signal loss
 *   wwvb_symbol.c  pulse width   -> symbol (0 / 1 / marker)
 *   wwvb_frame.c   symbols       -> 60-symbol frame (marker sync)
 *   wwvb_time.c    frame         -> decoded UTC time, trust, reference
 *   wwvb_sysfs.c   sysfs attributes
 *   wwvb_main.c    probe/remove, PPS registration, module boilerplate
 */

#ifndef WWVB_H
#define WWVB_H

#include <linux/types.h>
#include <linux/spinlock.h>
#include <linux/timer.h>
#include <linux/rtc.h>
#include <linux/pps_kernel.h>
#include <linux/interrupt.h>

struct gpio_desc;
struct attribute_group;

/* ---- Timing and thresholds ---- */

#define WWVB_FRAME_LEN 60

/* High-pulse width windows for each symbol (ms). */
#define WWVB_ZERO_MIN_MS 100
#define WWVB_ZERO_MAX_MS 300
#define WWVB_ONE_MIN_MS 400
#define WWVB_ONE_MAX_MS 600
#define WWVB_MARKER_MIN_MS 700
#define WWVB_MARKER_MAX_MS 900

/* Acceptable rising-edge to rising-edge period (ms). */
#define WWVB_PERIOD_MIN_MS 900
#define WWVB_PERIOD_MAX_MS 1100

/* No edge for this long means the signal is lost (ms). */
#define WWVB_SIGNAL_TIMEOUT_MS 1500

/* Consecutive, one-minute-apart frames needed before time is trusted. */
#define WWVB_TRUST_FRAMES 3

/* Reference is "tracking" if updated within this long, else holdover (s). */
#define WWVB_TRACKING_MAX_AGE_SEC 90
/* Reference expires entirely after this long without an update (s). */
#define WWVB_REFERENCE_EXPIRE_SEC 3600

/* ---- Types ---- */

enum wwvb_symbol {
	WWVB_INVALID = 0,
	WWVB_ZERO,
	WWVB_ONE,
	WWVB_MARKER,
};

enum wwvb_state {
	WWVB_SEARCHING = 0,
	WWVB_MARKER_FOUND,
	WWVB_SYNCHRONIZED,
};

enum wwvb_reference_state {
	WWVB_REF_UNAVAILABLE = 0,
	WWVB_REF_TRACKING,
	WWVB_REF_HOLDOVER,
	WWVB_REF_EXPIRED,
};

struct wwvb_device {
	struct gpio_desc *signal;
	int irq;

	/* Protects everything below. */
	spinlock_t lock;

	/* Edge / pulse measurement (wwvb_signal.c) */
	u64 irq_count;
	u64 duplicate_count;
	u64 edge_count;
	u64 last_edge_ns;
	u64 high_width_ns;
	u64 low_width_ns;
	u64 last_rising_ns;
	u64 symbol_period_ns;
	u64 period_error_count;
	bool have_rising;
	bool period_valid;
	bool have_edge;
	int last_level;

	/* Signal presence (wwvb_signal.c) */
	struct timer_list signal_timer;
	bool signal_present;
	u64 signal_loss_count;

	/* Symbol classification (wwvb_symbol.c) */
	enum wwvb_symbol last_symbol;
	u64 zero_count;
	u64 one_count;
	u64 marker_count;
	u64 invalid_count;

	/* Frame assembly (wwvb_frame.c) */
	enum wwvb_state state;
	enum wwvb_symbol frame[WWVB_FRAME_LEN];
	enum wwvb_symbol last_frame[WWVB_FRAME_LEN];
	unsigned int frame_index;
	u64 frame_count;
	u64 frame_error_count;
	u64 frame_start_ns;

	/* Time decode and validation (wwvb_time.c) */
	struct rtc_time decoded_time;
	bool time_valid;
	u64 decode_error_count;
	u64 decoded_frame_start_ns;
	time64_t decoded_epoch;
	unsigned int consistent_frame_count;
	u64 consistency_error_count;
	bool time_trusted;

	/* Trusted time reference (wwvb_time.c) */
	bool have_trusted_reference;
	time64_t trusted_epoch;
	u64 trusted_frame_start_ns;
	u64 trusted_update_ns;

	/* PPS output (wwvb_main.c, wwvb_signal.c) */
	struct pps_device *pps;
	struct pps_source_info pps_info;
	u64 pps_count;
};

/* ---- wwvb_signal.c ---- */
irqreturn_t wwvb_irq_handler(int irq, void *data);
void wwvb_signal_timeout(struct timer_list *timer);

/* ---- wwvb_symbol.c ---- */
void wwvb_process_pulse(struct wwvb_device *wwvb, u64 width_ns);
const char *wwvb_symbol_name(enum wwvb_symbol symbol);
char wwvb_symbol_char(enum wwvb_symbol symbol);

/* ---- wwvb_frame.c ---- */
void wwvb_decode_symbol(struct wwvb_device *wwvb, enum wwvb_symbol symbol);
void wwvb_reset_frame(struct wwvb_device *wwvb);

/* ---- wwvb_time.c ---- */
void wwvb_handle_complete_frame(struct wwvb_device *wwvb);
enum wwvb_reference_state wwvb_get_reference_state(struct wwvb_device *wwvb,
						   u64 now_ns);

/* ---- wwvb_sysfs.c ---- */
extern const struct attribute_group *wwvb_groups[];

#endif /* WWVB_H */
