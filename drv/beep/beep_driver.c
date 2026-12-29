/* FS6818M4 的 D15 蜂鸣器接 GPIOC29，每半周期翻转一次电平。 */
#include <linux/fs.h>
#include <linux/gpio.h>
#include <linux/kernel.h>
#include <linux/miscdevice.h>
#include <linux/module.h>
#include <linux/hrtimer.h>
#include <linux/jiffies.h>
#include <linux/mutex.h>
#include <linux/uaccess.h>
#include <mach/platform.h>
#include <mach/devices.h>
#include <mach/soc.h>
#include <uapi/beep_ioctl.h>

MODULE_LICENSE("GPL v2");
MODULE_DESCRIPTION("Driver for 6818M4's beep");
MODULE_AUTHOR("Farsight yanfa <support@farsight.com.cn>");
MODULE_VERSION("V1.1");

#define BEEP_GPIO (PAD_GPIO_C + 29)
static DEFINE_MUTEX(beep_lock);
static struct hrtimer beep_timer;
static ktime_t half_period;
static bool enabled, level;

/* 3200 Hz 对应 156.25 微秒半周期，低于随板内核的 1 ms 时钟节拍。 */
static ktime_t period_for_hz(unsigned int hz)
{
	return ktime_set(0, NSEC_PER_SEC / (2 * hz));
}

/* toggle_beep：切换蜂鸣器 GPIO 电平并重新安排下一次定时事件。 */
static enum hrtimer_restart toggle_beep(struct hrtimer *timer)
{
	level = !level;
	gpio_set_value(BEEP_GPIO, level);
	hrtimer_forward_now(timer, half_period);
	return HRTIMER_RESTART;
}

/* beep_open：打开蜂鸣器设备文件。 */
static int beep_open(struct inode *node, struct file *file)
{
	int ret = gpio_request(BEEP_GPIO, "beep");

	if (ret)
		return ret;
	/* 高精度定时器回调不允许访问需要睡眠的 GPIO。 */
	if (gpio_cansleep(BEEP_GPIO)) {
		gpio_free(BEEP_GPIO);
		return -EOPNOTSUPP;
	}
	nxp_soc_gpio_set_io_func(BEEP_GPIO, PAD_FUNC_ALT0);
	ret = gpio_direction_output(BEEP_GPIO, 0);
	if (ret) {
		gpio_free(BEEP_GPIO);
		return ret;
	}
	half_period = period_for_hz(BEEP_DEFAULT_HZ);
	hrtimer_init(&beep_timer, CLOCK_MONOTONIC, HRTIMER_MODE_REL);
	beep_timer.function = toggle_beep;
	return 0;
}

static void start_beep(void)
{
	if (enabled)
		return;
	level = true;
	gpio_set_value(BEEP_GPIO, level);
	hrtimer_start(&beep_timer, half_period, HRTIMER_MODE_REL);
	enabled = true;
}

static void stop_beep(void)
{
	/* 等待正在执行的回调结束，再拉低引脚，防止回调重新置高。 */
	hrtimer_cancel(&beep_timer);
	gpio_set_value(BEEP_GPIO, 0);
	enabled = false;
}

static int beep_release(struct inode *node, struct file *file)
{
	mutex_lock(&beep_lock);
	stop_beep();
	gpio_free(BEEP_GPIO);
	mutex_unlock(&beep_lock);
	return 0;
}

static long beep_ioctl(struct file *file, unsigned int cmd, unsigned long arg)
{
	int value = 0, ret = 0;
	bool restart;

	if ((cmd == BEEP_SET_HZ || cmd == BEEP_SET_FREQUENCY) &&
	    get_user(value, (int __user *)arg))
		return -EFAULT;
	mutex_lock(&beep_lock);
	switch (cmd) {
	case BEEP_ON:
		start_beep();
		break;
	case BEEP_OFF:
		stop_beep();
		break;
	case BEEP_SET_FREQUENCY:
		/* 兼容随板单项测试程序的旧接口。 */
		if (value < 0 || value > 100)
			value = 100;
		stop_beep();
		half_period = ns_to_ktime((u64)jiffies_to_usecs(max(value, 1)) * NSEC_PER_USEC);
		start_beep();
		break;
	case BEEP_SET_HZ:
		if (value < BEEP_MIN_HZ || value > BEEP_MAX_HZ) {
			ret = -EINVAL;
			break;
		}
		/* 先同步停止回调，确保 32 位 ARM 上不会读到更新了一半的周期。 */
		restart = enabled;
		if (restart)
			stop_beep();
		half_period = period_for_hz(value);
		if (restart)
			start_beep();
		break;
	default:
		ret = -ENOTTY;
	}
	mutex_unlock(&beep_lock);
	return ret;
}

static const struct file_operations beep_ops = {
	.owner = THIS_MODULE,
	.open = beep_open,
	.release = beep_release,
	.unlocked_ioctl = beep_ioctl,
};

static struct miscdevice beep = {
	.minor = MISC_DYNAMIC_MINOR,
	.name = "beep",
	.fops = &beep_ops,
};

static int __init beep_init(void)
{
	return misc_register(&beep);
}

static void __exit beep_exit(void)
{
	misc_deregister(&beep);
}

module_init(beep_init);
module_exit(beep_exit);
