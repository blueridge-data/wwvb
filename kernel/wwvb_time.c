/*
 * Time decoding and validation: converts a complete 60-symbol frame into UTC,
 * checks that consecutive frames are exactly one minute apart, and maintains
 * the trusted time reference used for PPS and estimated_time.
 */
#include <linux/errno.h>
#include <linux/ktime.h>
#include <linux/limits.h>

#include "wwvb.h"

/* Read `length` bits MSB-first starting at frame[start]. */
static unsigned int wwvb_decode_bits(const enum wwvb_symbol *frame,
				     unsigned int start, unsigned int length)
{
	unsigned int value = 0;
	unsigned int i;

	for (i = 0; i < length; i++) {
		value <<= 1;

		if (frame[start + i] == WWVB_ONE)
			value |= 1;
	}

	return value;
}

static int wwvb_decode_frame(const enum wwvb_symbol *frame, struct rtc_time *tm)
{
	unsigned int minute_units = wwvb_decode_bits(frame, 5, 4);
	unsigned int hour_units = wwvb_decode_bits(frame, 15, 4);
	unsigned int day_tens = wwvb_decode_bits(frame, 25, 4);
	unsigned int day_units = wwvb_decode_bits(frame, 30, 4);
	unsigned int year_tens = wwvb_decode_bits(frame, 45, 4);
	unsigned int year_units = wwvb_decode_bits(frame, 50, 4);
	unsigned int minute, hour, day, year;
	unsigned int days_in_year;
	time64_t timestamp;

	/* Validate individual BCD digits. */
	if (minute_units > 9 || hour_units > 9 || day_tens > 9 ||
	    day_units > 9 || year_tens > 9 || year_units > 9) {
		return -EINVAL;
	}

	minute = wwvb_decode_bits(frame, 1, 3) * 10 + minute_units;
	hour = wwvb_decode_bits(frame, 12, 2) * 10 + hour_units;
	day = wwvb_decode_bits(frame, 22, 2) * 100 + day_tens * 10 + day_units;
	year = 2000 + year_tens * 10 + year_units;

	days_in_year = is_leap_year(year) ? 366 : 365;

	/* Validate decoded values. */
	if (minute > 59 || hour > 23 || day == 0 || day > days_in_year)
		return -EINVAL;

	/* Convert day-of-year into a calendar date. */
	timestamp = mktime64(year, 1, 1, hour, minute, 0);
	timestamp += (time64_t)(day - 1) * 86400;

	rtc_time64_to_tm(timestamp, tm);

	return rtc_valid_tm(tm);
}

/*
 * Compare a newly decoded frame against the previous one. Time becomes
 * trusted after WWVB_TRUST_FRAMES consecutive frames that are 60 s apart
 * in both decoded UTC and local monotonic time.
 */
static void wwvb_validate_time(struct wwvb_device *wwvb, time64_t epoch,
			       u64 frame_start_ns)
{
	time64_t utc_delta;
	u64 monotonic_delta;

	if (!wwvb->time_valid || wwvb->consistent_frame_count == 0) {
		wwvb->consistent_frame_count = 1;
		wwvb->time_trusted = false;
		return;
	}

	utc_delta = epoch - wwvb->decoded_epoch;
	monotonic_delta = frame_start_ns - wwvb->decoded_frame_start_ns;

	if (utc_delta == 60 && monotonic_delta >= 59ULL * NSEC_PER_SEC &&
	    monotonic_delta <= 61ULL * NSEC_PER_SEC) {
		if (wwvb->consistent_frame_count < UINT_MAX)
			wwvb->consistent_frame_count++;
	} else {
		wwvb->consistency_error_count++;
		wwvb->consistent_frame_count = 1;
	}

	wwvb->time_trusted = wwvb->consistent_frame_count >= WWVB_TRUST_FRAMES;
}

static void wwvb_update_reference(struct wwvb_device *wwvb)
{
	if (!wwvb->time_trusted)
		return;

	wwvb->trusted_epoch = wwvb->decoded_epoch;
	wwvb->trusted_frame_start_ns = wwvb->decoded_frame_start_ns;
	wwvb->trusted_update_ns = ktime_get_ns();
	wwvb->have_trusted_reference = true;
}

/* Called with wwvb->lock held once wwvb->frame holds 60 symbols. */
void wwvb_handle_complete_frame(struct wwvb_device *wwvb)
{
	struct rtc_time tm;
	time64_t epoch;

	if (wwvb_decode_frame(wwvb->frame, &tm) != 0) {
		wwvb->time_valid = false;
		wwvb->time_trusted = false;
		wwvb->consistent_frame_count = 0;
		wwvb->decode_error_count++;
		return;
	}

	epoch = rtc_tm_to_time64(&tm);

	/* Must run before decoded_* are overwritten: compares against them. */
	wwvb_validate_time(wwvb, epoch, wwvb->frame_start_ns);

	wwvb->decoded_time = tm;
	wwvb->decoded_epoch = epoch;
	wwvb->decoded_frame_start_ns = wwvb->frame_start_ns;
	wwvb->time_valid = true;

	wwvb_update_reference(wwvb);
}

/* Called with wwvb->lock held. */
enum wwvb_reference_state wwvb_get_reference_state(struct wwvb_device *wwvb,
						   u64 now_ns)
{
	u64 age_ns;

	if (!wwvb->have_trusted_reference)
		return WWVB_REF_UNAVAILABLE;

	age_ns = now_ns - wwvb->trusted_update_ns;

	if (age_ns >= (u64)WWVB_REFERENCE_EXPIRE_SEC * NSEC_PER_SEC)
		return WWVB_REF_EXPIRED;

	if (wwvb->time_trusted && wwvb->signal_present &&
	    wwvb->state == WWVB_SYNCHRONIZED &&
	    age_ns < (u64)WWVB_TRACKING_MAX_AGE_SEC * NSEC_PER_SEC) {
		return WWVB_REF_TRACKING;
	}

	return WWVB_REF_HOLDOVER;
}
