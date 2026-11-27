/*
 * GPIO edge handling: measures high/low pulse widths and the symbol period,
 * hands completed high pulses to the symbol layer, emits PPS on rising edges,
 * and detects loss of signal.
 */
#include <linux/gpio/consumer.h>
#include <linux/jiffies.h>
#include <linux/ktime.h>
#include <linux/printk.h>

#include "wwvb.h"

/* A rising edge marks the start of each second. Measure the period. */
static void wwvb_process_rising_edge(struct wwvb_device *wwvb, u64 now)
{
	if (wwvb->have_rising) {
		wwvb->symbol_period_ns = now - wwvb->last_rising_ns;

		wwvb->period_valid =
			wwvb->symbol_period_ns >=
				WWVB_PERIOD_MIN_MS * NSEC_PER_MSEC &&
			wwvb->symbol_period_ns <=
				WWVB_PERIOD_MAX_MS * NSEC_PER_MSEC;

		if (!wwvb->period_valid)
			wwvb->period_error_count++;
	}

	wwvb->last_rising_ns = now;
	wwvb->have_rising = true;
}

irqreturn_t wwvb_irq_handler(int irq, void *data)
{
	struct wwvb_device *wwvb = data;
	struct pps_event_time pps_ts;
	u64 now = ktime_get_ns();
	u64 duration;
	int level;
	bool emit_pps = false;

	pps_get_ts(&pps_ts);

	level = gpiod_get_value(wwvb->signal);
	if (level < 0)
		return IRQ_HANDLED;

	spin_lock(&wwvb->lock);

	wwvb->irq_count++;

	if (wwvb->have_edge) {
		if (level == wwvb->last_level) {
			wwvb->duplicate_count++;
			goto out;
		}

		duration = now - wwvb->last_edge_ns;

		if (level) {
			wwvb->low_width_ns = duration;
		} else {
			/* Falling edge: the high pulse just ended, classify it. */
			wwvb->high_width_ns = duration;
			wwvb_process_pulse(wwvb, duration);
		}
	}

	if (level) {
		wwvb_process_rising_edge(wwvb, now);

		if (wwvb->period_valid &&
		    wwvb_get_reference_state(wwvb, now) == WWVB_REF_TRACKING) {
			emit_pps = true;
			wwvb->pps_count++;
		}
	}

	wwvb->edge_count++;
	wwvb->last_edge_ns = now;
	wwvb->last_level = level;
	wwvb->have_edge = true;

	if (!wwvb->signal_present) {
		wwvb->signal_present = true;
		pr_info("wwvb: signal detected\n");
	}

	mod_timer(&wwvb->signal_timer,
		  jiffies + msecs_to_jiffies(WWVB_SIGNAL_TIMEOUT_MS));

out:
	spin_unlock(&wwvb->lock);

	if (emit_pps)
		pps_event(wwvb->pps, &pps_ts, PPS_CAPTUREASSERT, NULL);

	return IRQ_HANDLED;
}

/* Fires when no edge has been seen for WWVB_SIGNAL_TIMEOUT_MS. */
void wwvb_signal_timeout(struct timer_list *timer)
{
	struct wwvb_device *wwvb =
		timer_container_of(wwvb, timer, signal_timer);
	unsigned long flags;
	u64 now;

	spin_lock_irqsave(&wwvb->lock, flags);

	now = ktime_get_ns();

	if (wwvb->signal_present &&
	    now - wwvb->last_edge_ns >=
		    WWVB_SIGNAL_TIMEOUT_MS * NSEC_PER_MSEC) {
		wwvb->signal_present = false;
		wwvb->signal_loss_count++;

		pr_warn("wwvb: signal lost\n");

		wwvb->have_edge = false;
		wwvb->have_rising = false;
		wwvb->period_valid = false;

		wwvb_reset_frame(wwvb);
	} else if (wwvb->signal_present) {
		mod_timer(&wwvb->signal_timer,
			  jiffies + msecs_to_jiffies(WWVB_SIGNAL_TIMEOUT_MS));
	}

	spin_unlock_irqrestore(&wwvb->lock, flags);
}
