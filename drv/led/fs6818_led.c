/* FS6818 三色灯。用户态决定闪烁时序，驱动只负责单色开关。 */
#include <linux/cdev.h>
#include <linux/fs.h>
#include <linux/gpio.h>
#include <linux/kernel.h>
#include <linux/module.h>
#include <linux/uaccess.h>
#include <mach/platform.h>
#include <mach/devices.h>
#include <mach/soc.h>
#include <uapi/led_ioctl.h>

#define LED_DEV MKDEV(500, 0)

struct led_pin {
	int color;
	unsigned int gpio;
	unsigned int function;
};

/* 按随板接线选择复用功能，由 BSP 处理引脚所在的寄存器和位偏移。 */
static const struct led_pin leds[] = {
	{ RED_LED,   PAD_GPIO_A + 28, PAD_FUNC_ALT0 },
	{ GREEN_LED, PAD_GPIO_B + 12, PAD_FUNC_ALT2 },
	{ BLUE_LED,  PAD_GPIO_E + 13, PAD_FUNC_ALT0 },
};
static struct cdev led_cdev;

static long led_ioctl(struct file *file, unsigned int cmd, unsigned long arg)
{
	int color;
	unsigned int i;

	if (cmd != LED_ON && cmd != LED_OFF)
		return -ENOTTY;
	/* HAL 传递 int 的地址，值为 'r'、'g' 或 'b'。 */
	if (get_user(color, (int __user *)arg))
		return -EFAULT;
	for (i = 0; i < ARRAY_SIZE(leds); i++) {
		if (leds[i].color == color) {
			nxp_soc_gpio_set_out_value(leds[i].gpio, cmd == LED_ON);
			return 0;
		}
	}
	return -EINVAL;
}

static const struct file_operations led_ops = {
	.owner = THIS_MODULE,
	.unlocked_ioctl = led_ioctl,
};

/* 只释放本模块成功申请的引脚，避免初始化中途失败时操作其他设备。 */
static void release_leds(unsigned int count)
{
	while (count) {
		unsigned int gpio = leds[--count].gpio;
		nxp_soc_gpio_set_out_value(gpio, PAD_LEVEL_LOW);
		gpio_free(gpio);
	}
}

static int __init led_init(void)
{
	unsigned int i;
	int ret = register_chrdev_region(LED_DEV, 1, "newled");

	if (ret) {
		pr_err("fs6818_led: cannot reserve device 500:0 (%d)\n", ret);
		return ret;
	}
	for (i = 0; i < ARRAY_SIZE(leds); i++) {
		unsigned int gpio = leds[i].gpio;
		ret = gpio_request(gpio, "newled");
		if (ret) {
			pr_err("fs6818_led: GPIO %u unavailable (%d), check /sys/class/leds\n",
			       gpio, ret);
			goto fail;
		}
		nxp_soc_gpio_set_io_func(gpio, leds[i].function);
		nxp_soc_gpio_set_out_value(gpio, PAD_LEVEL_LOW);
		nxp_soc_gpio_set_io_dir(gpio, PAD_MODE_OUT);
	}

	/* 三个引脚全部就绪后，才允许用户程序打开 /dev/led。 */
	cdev_init(&led_cdev, &led_ops);
	led_cdev.owner = THIS_MODULE;
	ret = cdev_add(&led_cdev, LED_DEV, 1);
	if (!ret)
		return 0;
fail:
	release_leds(i);
	unregister_chrdev_region(LED_DEV, 1);
	return ret;
}

static void __exit led_exit(void)
{
	cdev_del(&led_cdev);
	release_leds(ARRAY_SIZE(leds));
	unregister_chrdev_region(LED_DEV, 1);
}

module_init(led_init);
module_exit(led_exit);
MODULE_LICENSE("Dual BSD/GPL");
MODULE_DESCRIPTION("FS6818 RGB status LED");
