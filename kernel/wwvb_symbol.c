/*
 * Symbol classification: turns a high-pulse width into a WWVB symbol
 * (0 = 200 ms, 1 = 500 ms, marker = 800 ms) and passes it to the frame layer.
 */

#include <linux/ktime.h>

#include "wwvb.h"

static enum wwvb_symbol wwvb_classify(u64 width_ns)
{
	if (width_ns >= WWVB_ZERO_MIN_MS * NSEC_PER_MSEC &&
	    width_ns <= WWVB_ZERO_MAX_MS * NSEC_PER_MSEC) {
		return WWVB_ZERO;
	}

	if (width_ns >= WWVB_ONE_MIN_MS * NSEC_PER_MSEC &&
	    width_ns <= WWVB_ONE_MAX_MS * NSEC_PER_MSEC) {
		return WWVB_ONE;
	}

	if (width_ns >= WWVB_MARKER_MIN_MS * NSEC_PER_MSEC &&
	    width_ns <= WWVB_MARKER_MAX_MS * NSEC_PER_MSEC) {
		return WWVB_MARKER;
	}

	return WWVB_INVALID;
}

/* Called with wwvb->lock held. */
void wwvb_process_pulse(struct wwvb_device *wwvb, u64 width_ns)
{
	wwvb->last_symbol = wwvb_classify(width_ns);

	switch (wwvb->last_symbol) {
	case WWVB_ZERO:
		wwvb->zero_count++;
		break;
	case WWVB_ONE:
		wwvb->one_count++;
		break;
	case WWVB_MARKER:
		wwvb->marker_count++;
		break;
	case WWVB_INVALID:
		wwvb->invalid_count++;
		break;
	}

	wwvb_decode_symbol(wwvb, wwvb->last_symbol);
}

const char *wwvb_symbol_name(enum wwvb_symbol symbol)
{
	switch (symbol) {
	case WWVB_ZERO:
		return "0";
	case WWVB_ONE:
		return "1";
	case WWVB_MARKER:
		return "M";
	default:
		return "invalid";
	}
}

char wwvb_symbol_char(enum wwvb_symbol symbol)
{
	switch (symbol) {
	case WWVB_ZERO:
		return '0';
	case WWVB_ONE:
		return '1';
	case WWVB_MARKER:
		return 'M';
	default:
		return '?';
	}
}
