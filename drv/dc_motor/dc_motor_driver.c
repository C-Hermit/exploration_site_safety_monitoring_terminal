/* FS6818M4 直流电机。沿用随板 D12/D13 接线和 /dev/dc_motor 接口。 */
#include <linux/fs.h>
#include <linux/gpio.h>
#include <linux/i2c.h>
#include <linux/miscdevice.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/uaccess.h>
#include <mach/platform.h>
#include <mach/devices.h>
#include <mach/soc.h>
#include <uapi/dc_motor_ioctl.h>

MODULE_LICENSE("GPL v2");
MODULE_DESCRIPTION("Driver for 6818M4's dc_motor");
MODULE_AUTHOR("Farsight yanfa <support@farsight.com.cn>");
MODULE_VERSION("V1.1");

#define DEVICE_NAME "dc_motor"
#define DIR_GPIO (PAD_GPIO_C + 30)
#define FAN_GPIO (PAD_GPIO_C + 6)

/* 板上只有一路 DAC。与继电器共享 C30，申请失败时不能抢占引脚。 */
static DEFINE_MUTEX(motor_lock);
static struct i2c_client *motor_client;
static bool opened, running;
static u8 rate;

/* DAC 接收高四位和左移后的低四位。失败必须返回用户态，避免误报启动成功。 */
static int write_dac(u8 value)
{
	u8 bytes[] = { value >> 4, (value & 0x0f) << 4 };
	struct i2c_msg msg = {
		.addr = motor_client->addr,
		.flags = 0,
		.len = sizeof(bytes),
		.buf = bytes,
	};
	int ret, i;

	for (i = 0; i < 3; ++i) {
		ret = i2c_transfer(motor_client->adapter, &msg, 1);
		if (ret == 1)
			return 0;
	}
	return ret < 0 ? ret : -EIO;
}

static int motor_stop(void)
{
	gpio_set_value(DIR_GPIO, 0);
	running = false;
	rate = 0;
	return write_dac(0);
}

static void free_pins(void)
{
	gpio_free(FAN_GPIO);
	gpio_free(DIR_GPIO);
}

static int motor_open(struct inode *inode, struct file *file)
{
	int ret;

	mutex_lock(&motor_lock);
	if (!motor_client || opened) {
		ret = opened ? -EBUSY : -ENODEV;
		goto out;
	}
	ret = gpio_request(DIR_GPIO, "dc_motor_dir");
	if (ret)
		goto out;
	ret = gpio_request(FAN_GPIO, "dc_motor_fan");
	if (ret) {
		gpio_free(DIR_GPIO);
		goto out;
	}

	/* S5P6818 的 C30 与 C6 分别使用 ALT0 和 ALT1 进入 GPIO 模式。 */
	nxp_soc_gpio_set_io_func(DIR_GPIO, PAD_FUNC_ALT0);
	nxp_soc_gpio_set_io_func(FAN_GPIO, PAD_FUNC_ALT1);
	ret = gpio_direction_output(DIR_GPIO, 0);
	if (!ret)
		ret = gpio_direction_output(FAN_GPIO, 0);
	if (!ret)
		ret = motor_stop();
	if (ret)
		free_pins();
	else
		opened = true;
out:
	mutex_unlock(&motor_lock);
	return ret;
}

static long motor_ioctl(struct file *file, unsigned int cmd, unsigned long arg)
{
	int data = 0, ret = 0;

	if ((cmd == DC_MOTOR_DIR || cmd == DC_MOTOR_RATE) &&
	    get_user(data, (int __user *)arg))
		return -EFAULT;

	mutex_lock(&motor_lock);
	if (!motor_client || !opened) {
		ret = -ENODEV;
		goto out;
	}
	switch (cmd) {
	case DC_MOTOR_ON:
		if (!running) {
			gpio_set_value(DIR_GPIO, 0);
			ret = write_dac(rate);
			running = !ret;
		}
		break;
	case DC_MOTOR_OFF:
		ret = motor_stop();
		break;
	case DC_MOTOR_DIR:
		if (data != 0 && data != 1)
			ret = -EINVAL;
		else if (running)
			gpio_set_value(DIR_GPIO, data);
		break;
	case DC_MOTOR_RATE:
		if (data < 0 || data > 255) {
			ret = -EINVAL;
			break;
		}
		/* 停机时只保存设定值，显式 ON 后才给 DAC 输出。 */
		if (running)
			ret = write_dac(data);
		if (!ret)
			rate = data;
		break;
	default:
		ret = -ENOTTY;
	}
out:
	mutex_unlock(&motor_lock);
	return ret;
}

static int motor_release(struct inode *inode, struct file *file)
{
	mutex_lock(&motor_lock);
	if (motor_client && opened) {
		if (motor_stop())
			dev_err(&motor_client->dev, "failed to stop motor on close\n");
		free_pins();
	}
	opened = false;
	mutex_unlock(&motor_lock);
	return 0;
}

static const struct file_operations motor_ops = {
	.owner = THIS_MODULE,
	.open = motor_open,
	.release = motor_release,
	.unlocked_ioctl = motor_ioctl,
};

static struct miscdevice motor_misc = {
	.minor = MISC_DYNAMIC_MINOR,
	.name = DEVICE_NAME,
	.fops = &motor_ops,
};

/* 随板 device.c 已在 I2C-2 注册地址 0x4d 的 dc_motor，不能再次创建设备。 */
static int motor_probe(struct i2c_client *client, const struct i2c_device_id *id)
{
	int ret;

	if (!i2c_check_functionality(client->adapter, I2C_FUNC_I2C))
		return -ENODEV;
	mutex_lock(&motor_lock);
	if (motor_client || opened) {
		mutex_unlock(&motor_lock);
		return -EBUSY;
	}
	motor_client = client;
	mutex_unlock(&motor_lock);
	ret = misc_register(&motor_misc);
	if (ret) {
		mutex_lock(&motor_lock);
		motor_client = NULL;
		mutex_unlock(&motor_lock);
	}
	return ret;
}

static int motor_remove(struct i2c_client *client)
{
	misc_deregister(&motor_misc);
	mutex_lock(&motor_lock);
	if (opened) {
		if (motor_stop())
			dev_err(&client->dev, "failed to stop motor on remove\n");
		free_pins();
	}
	motor_client = NULL;
	mutex_unlock(&motor_lock);
	return 0;
}

static const struct i2c_device_id motor_ids[] = {
	{ DEVICE_NAME, 0 },
	{ }
};
MODULE_DEVICE_TABLE(i2c, motor_ids);

static struct i2c_driver motor_driver = {
	.driver = {
		.name = DEVICE_NAME,
		.owner = THIS_MODULE,
	},
	.probe = motor_probe,
	.remove = motor_remove,
	.id_table = motor_ids,
};
module_i2c_driver(motor_driver);
