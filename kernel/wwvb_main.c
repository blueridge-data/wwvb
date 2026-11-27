/*
 * WWVB GPIO receiver driver: probe/remove, PPS registration, module glue.
 * See wwvb.h for an overview of how the source files fit together.
 */

#include <linux/module.h>
#include <linux/platform_device.h>
#include <linux/of.h>
#include <linux/device.h>
#include <linux/gpio/consumer.h>
#include <linux/slab.h>
#include <linux/string.h>

#include "wwvb.h"

static int wwvb_register_pps(struct platform_device *pdev,
			     struct wwvb_device *wwvb)
{
	strscpy(wwvb->pps_info.name, "wwvb", sizeof(wwvb->pps_info.name));

	wwvb->pps_info.mode = PPS_CAPTUREASSERT | PPS_OFFSETASSERT |
			      PPS_CANWAIT | PPS_TSFMT_TSPEC;
	wwvb->pps_info.owner = THIS_MODULE;
	wwvb->pps_info.dev = &pdev->dev;

	wwvb->pps = pps_register_source(&wwvb->pps_info, PPS_CAPTUREASSERT);
	if (IS_ERR(wwvb->pps))
		return PTR_ERR(wwvb->pps);

	dev_info(&pdev->dev, "Registered PPS source as pps%d\n", wwvb->pps->id);

	return 0;
}

static int wwvb_probe(struct platform_device *pdev)
{
	struct wwvb_device *wwvb;
	int ret;

	wwvb = devm_kzalloc(&pdev->dev, sizeof(*wwvb), GFP_KERNEL);
	if (!wwvb)
		return -ENOMEM;

	spin_lock_init(&wwvb->lock);
	timer_setup(&wwvb->signal_timer, wwvb_signal_timeout, 0);

	wwvb->signal = devm_gpiod_get(&pdev->dev, "signal", GPIOD_IN);
	if (IS_ERR(wwvb->signal)) {
		return dev_err_probe(&pdev->dev, PTR_ERR(wwvb->signal),
				     "Failed to acquire GPIO\n");
	}

	if (gpiod_cansleep(wwvb->signal)) {
		return dev_err_probe(&pdev->dev, -EINVAL,
				     "GPIO must not require sleeping\n");
	}

	wwvb->irq = gpiod_to_irq(wwvb->signal);
	if (wwvb->irq < 0) {
		return dev_err_probe(&pdev->dev, wwvb->irq,
				     "Failed to map GPIO to IRQ\n");
	}

	platform_set_drvdata(pdev, wwvb);

	ret = wwvb_register_pps(pdev, wwvb);
	if (ret) {
		return dev_err_probe(&pdev->dev, ret,
				     "Failed to register PPS\n");
	}

	ret = devm_request_irq(&pdev->dev, wwvb->irq, wwvb_irq_handler,
			       IRQF_TRIGGER_RISING | IRQF_TRIGGER_FALLING,
			       "wwvb", wwvb);
	if (ret) {
		pps_unregister_source(wwvb->pps);
		return dev_err_probe(&pdev->dev, ret,
				     "Failed to request IRQ\n");
	}

	dev_info(&pdev->dev, "WWVB initialized on IRQ %d\n", wwvb->irq);

	return 0;
}

static void wwvb_remove(struct platform_device *pdev)
{
	struct wwvb_device *wwvb = platform_get_drvdata(pdev);

	disable_irq(wwvb->irq);
	timer_shutdown_sync(&wwvb->signal_timer);
	pps_unregister_source(wwvb->pps);

	dev_info(&pdev->dev, "WWVB removed\n");
}

static const struct of_device_id wwvb_of_match[] = {
	{ .compatible = "custom,wwvb-receiver" },
	{}
};
MODULE_DEVICE_TABLE(of, wwvb_of_match);

static struct platform_driver wwvb_driver = {
	.probe = wwvb_probe,
	.remove = wwvb_remove,
	.driver = {
		.name = "wwvb",
		.of_match_table = wwvb_of_match,
		.dev_groups = wwvb_groups,
	},
};

module_platform_driver(wwvb_driver);

MODULE_LICENSE("GPL");
MODULE_AUTHOR("Ryan");
MODULE_DESCRIPTION("WWVB GPIO receiver driver");
