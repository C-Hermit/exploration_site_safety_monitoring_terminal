/* FS6818M4 的 D16 继电器接 GPIOC30，高电平吸合，打开和释放设备时均拉低。 */
#include <linux/module.h>
#include <linux/fs.h>
#include <linux/gpio.h>
#include <linux/miscdevice.h>
#include <linux/uaccess.h>
#include <mach/platform.h>
#include <mach/devices.h>
#include <mach/soc.h>
#include <uapi/relay_ioctl.h>

/* RELAY_GPIO：继电器使用的 GPIOC30 引脚编号。 */
#define RELAY_GPIO (PAD_GPIO_C + 30)

static int relay_open(struct inode *node, struct file *file)
{
	int ret = gpio_request(RELAY_GPIO, "relay");
	if (ret)
		return ret;
	nxp_soc_gpio_set_io_func(RELAY_GPIO, PAD_FUNC_ALT0);
	ret = gpio_direction_output(RELAY_GPIO, 0);
	if (ret)
		gpio_free(RELAY_GPIO);
	return ret;
}

/* relay_ioctl：处理继电器开关和状态查询 ioctl。 */
static long relay_ioctl(struct file *file, unsigned int cmd, unsigned long arg)
{
	int state;
	switch (cmd) {
	case RELAY_ON:
	case RELAY_OFF:
		gpio_set_value(RELAY_GPIO, cmd == RELAY_ON);
		return 0;
	case RELAY_STATE:
		/* 回读的是引脚电平，实际风机运行情况需单独反馈。 */
		state = !!gpio_get_value(RELAY_GPIO);
		return put_user(state, (int __user *)arg);
	default:
		return -ENOTTY;
	}
}

static int relay_release(struct inode *node, struct file *file)
{
	gpio_set_value(RELAY_GPIO, 0);
	gpio_free(RELAY_GPIO);
	return 0;
}

static const struct file_operations relay_ops = {
	.owner = THIS_MODULE,
	.open = relay_open,
	.unlocked_ioctl = relay_ioctl,
	.release = relay_release,
};

static struct miscdevice relay = {
	.minor = MISC_DYNAMIC_MINOR,
	.name = "relay",
	.fops = &relay_ops,
};

static int __init relay_init(void)
{
	return misc_register(&relay);
}

static void __exit relay_exit(void)
{
	misc_deregister(&relay);
}

module_init(relay_init);
module_exit(relay_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("FS6818M4 D16 relay");
