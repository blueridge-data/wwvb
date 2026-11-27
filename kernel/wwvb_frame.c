/*
 * Frame assembly: synchronizes on the double marker (second 59 followed by
 * second 0), collects 60 symbols, checks that markers land at the expected
 * positions, and hands each complete frame to the time layer.
 */
#include <linux/string.h>

#include "wwvb.h"

/* Markers occur at seconds 0, 9, 19, 29, 39, 49 and 59. */
static bool wwvb_is_marker_position(unsigned int index)
{
	return index == 0 || index == 9 || index == 19 || index == 29 ||
	       index == 39 || index == 49 || index == 59;
}

void wwvb_reset_frame(struct wwvb_device *wwvb)
{
	wwvb->state = WWVB_SEARCHING;
	wwvb->frame_index = 0;

	wwvb->time_trusted = false;
	wwvb->consistent_frame_count = 0;
}

/* Store one in-sync symbol; returns true when the frame is complete. */
static bool wwvb_store_symbol(struct wwvb_device *wwvb, enum wwvb_symbol symbol)
{
	bool expected_marker = wwvb_is_marker_position(wwvb->frame_index);
	bool actual_marker = symbol == WWVB_MARKER;

	if (expected_marker != actual_marker) {
		wwvb->frame_error_count++;
		wwvb_reset_frame(wwvb);

		/* An unexpected marker may be the first half of a new sync. */
		if (actual_marker)
			wwvb->state = WWVB_MARKER_FOUND;

		return false;
	}

	if (wwvb->frame_index == 0)
		wwvb->frame_start_ns = wwvb->last_rising_ns;

	wwvb->frame[wwvb->frame_index++] = symbol;

	return wwvb->frame_index == WWVB_FRAME_LEN;
}

/* Called with wwvb->lock held. */
void wwvb_decode_symbol(struct wwvb_device *wwvb, enum wwvb_symbol symbol)
{
	if (symbol == WWVB_INVALID || !wwvb->period_valid) {
		if (wwvb->state == WWVB_SYNCHRONIZED)
			wwvb->frame_error_count++;

		wwvb_reset_frame(wwvb);
		return;
	}

	switch (wwvb->state) {
	case WWVB_SEARCHING:
		if (symbol == WWVB_MARKER)
			wwvb->state = WWVB_MARKER_FOUND;
		break;

	case WWVB_MARKER_FOUND:
		/* Two markers in a row = second 59 then second 0. */
		if (symbol == WWVB_MARKER) {
			wwvb->state = WWVB_SYNCHRONIZED;
			wwvb->frame_start_ns = wwvb->last_rising_ns;
			wwvb->frame[0] = WWVB_MARKER;
			wwvb->frame_index = 1;
		} else {
			wwvb_reset_frame(wwvb);
		}
		break;

	case WWVB_SYNCHRONIZED:
		if (wwvb_store_symbol(wwvb, symbol)) {
			memcpy(wwvb->last_frame, wwvb->frame,
			       sizeof(wwvb->frame));
			wwvb->frame_count++;

			wwvb_handle_complete_frame(wwvb);

			wwvb->frame_index = 0;
		}
		break;
	}
}
