/*
 * sysfs attributes (read-only), under /sys/devices/platform/wwvb-receiver/.
 */

#include <linux/device.h>
#include <linux/gpio/consumer.h>
#include <linux/ktime.h>
#include <linux/math64.h>
#include <linux/string.h>
#include <linux/sysfs.h>

#include "wwvb.h"

/*
 * Simple attributes: copy one field under the lock and print it.
 *   _name  attribute (file) name
 *   _field struct wwvb_device member
 *   _type  type to copy the member into
 *   _fmt   printf format
 *   _div   divisor applied before printing (1 = none)
 */
#define WWVB_ATTR_FIELD(_name, _field, _type, _fmt, _div)                     \
	static ssize_t _name##_show(struct device *dev,                       \
				    struct device_attribute *attr, char *buf) \
	{                                                                     \
		struct wwvb_device *wwvb = dev_get_drvdata(dev);              \
		unsigned long flags;                                          \
		_type val;                                                    \
                                                                              \
		spin_lock_irqsave(&wwvb->lock, flags);                        \
		val = wwvb->_field;                                           \
		spin_unlock_irqrestore(&wwvb->lock, flags);                   \
                                                                              \
		return sysfs_emit(buf, _fmt "\n", val / (_div));              \
	}                                                                     \
	static DEVICE_ATTR_RO(_name)

#define WWVB_ATTR_U64(_name, _field) \
	WWVB_ATTR_FIELD(_name, _field, u64, "%llu", 1)
#define WWVB_ATTR_UINT(_name, _field) \
	WWVB_ATTR_FIELD(_name, _field, unsigned int, "%u", 1)
#define WWVB_ATTR_BOOL(_name, _field) \
	WWVB_ATTR_FIELD(_name, _field, bool, "%d", 1)
#define WWVB_ATTR_MS(_name, _field) \
	WWVB_ATTR_FIELD(_name, _field, u64, "%llu", NSEC_PER_MSEC)

/* ---- Edges and pulses ---- */
WWVB_ATTR_U64(edge_count, edge_count);
WWVB_ATTR_U64(irq_count, irq_count);
WWVB_ATTR_U64(duplicate_count, duplicate_count);
WWVB_ATTR_MS(high_width_ms, high_width_ns);
WWVB_ATTR_MS(low_width_ms, low_width_ns);
WWVB_ATTR_MS(symbol_period_ms, symbol_period_ns);
WWVB_ATTR_BOOL(period_valid, period_valid);
WWVB_ATTR_U64(period_error_count, period_error_count);
WWVB_ATTR_BOOL(signal_present, signal_present);
WWVB_ATTR_U64(signal_loss_count, signal_loss_count);

/* ---- Symbols ---- */
WWVB_ATTR_U64(zero_count, zero_count);
WWVB_ATTR_U64(one_count, one_count);
WWVB_ATTR_U64(marker_count, marker_count);
WWVB_ATTR_U64(invalid_count, invalid_count);

/* ---- Frames ---- */
WWVB_ATTR_UINT(frame_index, frame_index);
WWVB_ATTR_U64(frame_count, frame_count);
WWVB_ATTR_U64(frame_error_count, frame_error_count);

/* ---- Time ---- */
WWVB_ATTR_BOOL(time_valid, time_valid);
WWVB_ATTR_U64(decode_error_count, decode_error_count);
WWVB_ATTR_BOOL(time_trusted, time_trusted);
WWVB_ATTR_UINT(consistent_frame_count, consistent_frame_count);
WWVB_ATTR_U64(consistency_error_count, consistency_error_count);

/* ---- PPS ---- */
WWVB_ATTR_U64(pps_count, pps_count);

/* ---- Attributes that need more than a single field ---- */

static ssize_t signal_show(struct device *dev, struct device_attribute *attr,
			   char *buf)
{
	struct wwvb_device *wwvb = dev_get_drvdata(dev);
	int value;

	value = gpiod_get_value_cansleep(wwvb->signal);
	if (value < 0)
		return value;

	return sysfs_emit(buf, "%d\n", value);
}
static DEVICE_ATTR_RO(signal);

static ssize_t status_show(struct device *dev, struct device_attribute *attr,
			   char *buf)
{
	struct wwvb_device *wwvb = dev_get_drvdata(dev);
	unsigned long flags;
	enum wwvb_state state;

	spin_lock_irqsave(&wwvb->lock, flags);
	state = wwvb->state;
	spin_unlock_irqrestore(&wwvb->lock, flags);

	switch (state) {
	case WWVB_SEARCHING:
		return sysfs_emit(buf, "searching\n");
	case WWVB_MARKER_FOUND:
		return sysfs_emit(buf, "marker_found\n");
	case WWVB_SYNCHRONIZED:
		return sysfs_emit(buf, "synchronized\n");
	default:
		return sysfs_emit(buf, "unknown\n");
	}
}
static DEVICE_ATTR_RO(status);

static ssize_t last_symbol_show(struct device *dev,
				struct device_attribute *attr, char *buf)
{
	struct wwvb_device *wwvb = dev_get_drvdata(dev);
	unsigned long flags;
	enum wwvb_symbol symbol;

	spin_lock_irqsave(&wwvb->lock, flags);
	symbol = wwvb->last_symbol;
	spin_unlock_irqrestore(&wwvb->lock, flags);

	return sysfs_emit(buf, "%s\n", wwvb_symbol_name(symbol));
}
static DEVICE_ATTR_RO(last_symbol);

static ssize_t last_frame_show(struct device *dev,
			       struct device_attribute *attr, char *buf)
{
	struct wwvb_device *wwvb = dev_get_drvdata(dev);
	enum wwvb_symbol frame[WWVB_FRAME_LEN];
	char symbols[WWVB_FRAME_LEN + 1];
	unsigned long flags;
	unsigned int i;
	u64 count;

	spin_lock_irqsave(&wwvb->lock, flags);
	count = wwvb->frame_count;
	memcpy(frame, wwvb->last_frame, sizeof(frame));
	spin_unlock_irqrestore(&wwvb->lock, flags);

	if (!count)
		return sysfs_emit(buf, "unavailable\n");

	for (i = 0; i < WWVB_FRAME_LEN; i++)
		symbols[i] = wwvb_symbol_char(frame[i]);
	symbols[WWVB_FRAME_LEN] = '\0';

	return sysfs_emit(buf, "%s\n", symbols);
}
static DEVICE_ATTR_RO(last_frame);

static ssize_t decoded_time_show(struct device *dev,
				 struct device_attribute *attr, char *buf)
{
	struct wwvb_device *wwvb = dev_get_drvdata(dev);
	struct rtc_time tm;
	unsigned long flags;
	bool valid;

	spin_lock_irqsave(&wwvb->lock, flags);
	valid = wwvb->time_valid;
	tm = wwvb->decoded_time;
	spin_unlock_irqrestore(&wwvb->lock, flags);

	if (!valid)
		return sysfs_emit(buf, "unavailable\n");

	return sysfs_emit(buf, "%04d-%02d-%02dT%02d:%02d:%02dZ\n",
			  tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday,
			  tm.tm_hour, tm.tm_min, tm.tm_sec);
}
static DEVICE_ATTR_RO(decoded_time);

/* Trusted reference time plus elapsed monotonic time since that frame. */
static ssize_t estimated_time_show(struct device *dev,
				   struct device_attribute *attr, char *buf)
{
	struct wwvb_device *wwvb = dev_get_drvdata(dev);
	enum wwvb_reference_state state;
	struct rtc_time tm;
	unsigned long flags;
	time64_t epoch;
	u64 start_ns, now_ns, elapsed_sec;
	u32 remainder_ns;

	spin_lock_irqsave(&wwvb->lock, flags);
	now_ns = ktime_get_ns();
	state = wwvb_get_reference_state(wwvb, now_ns);
	epoch = wwvb->trusted_epoch;
	start_ns = wwvb->trusted_frame_start_ns;
	spin_unlock_irqrestore(&wwvb->lock, flags);

	if (state == WWVB_REF_UNAVAILABLE || state == WWVB_REF_EXPIRED)
		return sysfs_emit(buf, "unavailable\n");

	elapsed_sec =
		div_u64_rem(now_ns - start_ns, NSEC_PER_SEC, &remainder_ns);
	epoch += (time64_t)elapsed_sec;

	rtc_time64_to_tm(epoch, &tm);

	return sysfs_emit(buf, "%04d-%02d-%02dT%02d:%02d:%02d.%09uZ\n",
			  tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday,
			  tm.tm_hour, tm.tm_min, tm.tm_sec, remainder_ns);
}
static DEVICE_ATTR_RO(estimated_time);

static ssize_t reference_state_show(struct device *dev,
				    struct device_attribute *attr, char *buf)
{
	struct wwvb_device *wwvb = dev_get_drvdata(dev);
	enum wwvb_reference_state state;
	unsigned long flags;

	spin_lock_irqsave(&wwvb->lock, flags);
	state = wwvb_get_reference_state(wwvb, ktime_get_ns());
	spin_unlock_irqrestore(&wwvb->lock, flags);

	switch (state) {
	case WWVB_REF_UNAVAILABLE:
		return sysfs_emit(buf, "unavailable\n");
	case WWVB_REF_TRACKING:
		return sysfs_emit(buf, "tracking\n");
	case WWVB_REF_HOLDOVER:
		return sysfs_emit(buf, "holdover\n");
	case WWVB_REF_EXPIRED:
		return sysfs_emit(buf, "expired\n");
	default:
		return sysfs_emit(buf, "unknown\n");
	}
}
static DEVICE_ATTR_RO(reference_state);

static ssize_t reference_age_sec_show(struct device *dev,
				      struct device_attribute *attr, char *buf)
{
	struct wwvb_device *wwvb = dev_get_drvdata(dev);
	unsigned long flags;
	u64 age_ns = 0;
	bool available;

	spin_lock_irqsave(&wwvb->lock, flags);
	available = wwvb->have_trusted_reference;
	if (available)
		age_ns = ktime_get_ns() - wwvb->trusted_update_ns;
	spin_unlock_irqrestore(&wwvb->lock, flags);

	if (!available)
		return sysfs_emit(buf, "unavailable\n");

	return sysfs_emit(buf, "%llu\n", div_u64(age_ns, NSEC_PER_SEC));
}
static DEVICE_ATTR_RO(reference_age_sec);

static struct attribute *wwvb_attrs[] = {
	&dev_attr_status.attr,
	&dev_attr_signal.attr,
	&dev_attr_edge_count.attr,
	&dev_attr_irq_count.attr,
	&dev_attr_duplicate_count.attr,
	&dev_attr_high_width_ms.attr,
	&dev_attr_low_width_ms.attr,
	&dev_attr_last_symbol.attr,
	&dev_attr_zero_count.attr,
	&dev_attr_one_count.attr,
	&dev_attr_marker_count.attr,
	&dev_attr_invalid_count.attr,
	&dev_attr_symbol_period_ms.attr,
	&dev_attr_period_valid.attr,
	&dev_attr_period_error_count.attr,
	&dev_attr_frame_index.attr,
	&dev_attr_frame_count.attr,
	&dev_attr_frame_error_count.attr,
	&dev_attr_last_frame.attr,
	&dev_attr_decoded_time.attr,
	&dev_attr_time_valid.attr,
	&dev_attr_decode_error_count.attr,
	&dev_attr_estimated_time.attr,
	&dev_attr_time_trusted.attr,
	&dev_attr_consistent_frame_count.attr,
	&dev_attr_consistency_error_count.attr,
	&dev_attr_signal_present.attr,
	&dev_attr_signal_loss_count.attr,
	&dev_attr_reference_state.attr,
	&dev_attr_reference_age_sec.attr,
	&dev_attr_pps_count.attr,
	NULL,
};

static const struct attribute_group wwvb_group = {
	.attrs = wwvb_attrs,
};

const struct attribute_group *wwvb_groups[] = {
	&wwvb_group,
	NULL,
};
