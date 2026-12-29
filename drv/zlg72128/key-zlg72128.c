/* ZLG72128 同时提供 Linux input 键盘和 /dev/zlg72128-N 数码管接口。 */
#include <linux/fs.h>
#include <linux/i2c.h>
#include <linux/input.h>
#include <linux/kernel.h>
#include <linux/jiffies.h>
#include <linux/miscdevice.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/uaccess.h>
#include <linux/workqueue.h>
#include <uapi/zlg72128_ioctl.h>

#define DRIVER_NAME "zlg72128"
#define DISPLAY_ADDR 0x30   /* 随板模块 A4 悬空或接高电平 */
#define REG_KEY 0x01
#define REG_FUNCTION 0x03
#define REG_DIGITS 0x10
#define DISPLAY_REG_COUNT 12
#define COMMON_KEYS 24
/* 50 ms 轮询缩短功能键 1、2、3 的按下检测间隔。 */
#define POLL_INTERVAL msecs_to_jiffies(50)

/* 沿用教学板键码，hal/zlg72128.c 再映射为键帽上的字符。 */
static const unsigned short key_codes[] = {
	29, 2, 3, 4, 5, 6, 7, 8,
	9, 10, 11, 12, 13, 14, 15, 16,
	17, 18, 19, 20, 21, 22, 23, 24,
	254, 253, 251, 247, 127, 128, 129, 130
};

struct zlg_device {
	bool registered;
	char name[20];
	struct miscdevice display;
	struct mutex display_lock;
	struct i2c_adapter *adapter;
	struct input_dev *keyboard;
	u8 function_keys;
	struct delayed_work poll;
};

static struct zlg_device devices[8];

/* 先写寄存器地址，再通过同一次 I2C 传输读回连续字节。 */
static int read_registers(struct zlg_device *dev, u8 reg, u8 *data, int count)
{
	struct i2c_msg messages[] = {
		{ .addr = DISPLAY_ADDR, .buf = &reg, .len = 1 },
		{ .addr = DISPLAY_ADDR, .flags = I2C_M_RD, .buf = data, .len = count }
	};

	return i2c_transfer(dev->adapter, messages, 2) == 2 ? 0 : -EIO;
}

/* 从 DispBuf0 起连续写完显示 RAM。剩余四位清空，避免旧段码残留。 */
static int write_frame(struct zlg_device *dev, const struct zlg72128_frame *frame)
{
	u8 data[1 + DISPLAY_REG_COUNT] = { REG_DIGITS };
	struct i2c_msg msg = { .addr = DISPLAY_ADDR, .buf = data, .len = sizeof(data) };

	memcpy(data + 1, frame->segments, sizeof(frame->segments));
	return i2c_transfer(dev->adapter, &msg, 1) == 1 ? 0 : -EIO;
}

static void poll_keyboard(struct work_struct *work)
{
	struct zlg_device *dev = container_of(to_delayed_work(work), struct zlg_device, poll);
	u8 key, functions, changed;
	unsigned int i;

	if (read_registers(dev, REG_KEY, &key, 1))
		goto retry;
	if (key) {
		if (key > COMMON_KEYS)
			goto retry;
		/* 普通键只上报键号。先释放旧状态，使连续按同一键也能产生按下事件。 */
		input_report_key(dev->keyboard, key_codes[key - 1], 0);
		input_report_key(dev->keyboard, key_codes[key - 1], 1);
		input_sync(dev->keyboard);
	} else {
		/* 功能键低电平有效。逐位比较本次与上次电平，只上报变化的键。 */
		if (read_registers(dev, REG_FUNCTION, &functions, 1))
			goto retry;
		changed = functions ^ dev->function_keys;
		dev->function_keys = functions;
		for (i = 0; i < 8; ++i)
			if (changed & BIT(i))
				input_report_key(dev->keyboard, key_codes[COMMON_KEYS + i],
						 !(functions & BIT(i)));
		if (changed)
			input_sync(dev->keyboard);
	}
retry:
	schedule_delayed_work(&dev->poll, POLL_INTERVAL);
}

static int register_keyboard(struct zlg_device *dev)
{
	unsigned int i;
	int ret;

	dev->keyboard = input_allocate_device();
	if (!dev->keyboard)
		return -ENOMEM;
	dev->keyboard->name = "i2cKEY";
	dev->function_keys = 0xff;
	for (i = 0; i < ARRAY_SIZE(key_codes); ++i)
		input_set_capability(dev->keyboard, EV_KEY, key_codes[i]);
	ret = input_register_device(dev->keyboard);
	if (ret)
		input_free_device(dev->keyboard);
	return ret;
}

static int display_open(struct inode *node, struct file *file)
{
	/* misc_open 已将当前杂项设备写入 private_data。 */
	file->private_data = container_of(file->private_data, struct zlg_device, display);
	return 0;
}

static long display_ioctl(struct file *file, unsigned int cmd, unsigned long arg)
{
	struct zlg_device *dev = file->private_data;
	struct zlg72128_frame frame;
	int ret = 0;

	if (cmd == ZLG72128_DISPLAY_FRAME) {
		if (copy_from_user(&frame, (void __user *)arg, sizeof(frame)))
			return -EFAULT;
	} else if (cmd != ZLG72128_DIGITRON_DISP_NUM) {
		return -ENOTTY;
	}

	mutex_lock(&dev->display_lock);
	if (cmd == ZLG72128_DIGITRON_DISP_NUM) {
		/* 单项按键测试仍使用原来的一位移入接口。 */
		ret = read_registers(dev, REG_DIGITS, frame.segments, sizeof(frame.segments));
		if (!ret) {
			if (frame.segments[0])
				memmove(frame.segments + 1, frame.segments, sizeof(frame.segments) - 1);
			frame.segments[0] = arg;
		}
	}
	if (!ret)
		ret = write_frame(dev, &frame);
	mutex_unlock(&dev->display_lock);
	return ret;
}

static const struct file_operations display_ops = {
	.owner = THIS_MODULE,
	.open = display_open,
	.unlocked_ioctl = display_ioctl,
};

static int zlg72128_probe(struct i2c_client *client, const struct i2c_device_id *id)
{
	struct zlg_device *dev;
	unsigned int i;
	int ret;

	for (i = 0; i < ARRAY_SIZE(devices); ++i)
		if (!devices[i].registered)
			break;
	if (i == ARRAY_SIZE(devices))
		return -ENOSPC;

	dev = &devices[i];
	dev->adapter = client->adapter;
	ret = register_keyboard(dev);
	if (ret)
		return ret;

	snprintf(dev->name, sizeof(dev->name), DRIVER_NAME "-%u", i);
	mutex_init(&dev->display_lock);
	dev->display.minor = MISC_DYNAMIC_MINOR;
	dev->display.name = dev->name;
	dev->display.fops = &display_ops;
	ret = misc_register(&dev->display);
	if (ret) {
		input_unregister_device(dev->keyboard);
		return ret;
	}
	dev->registered = true;
	i2c_set_clientdata(client, dev);
	INIT_DELAYED_WORK(&dev->poll, poll_keyboard);
	schedule_delayed_work(&dev->poll, POLL_INTERVAL);
	return 0;
}

static int zlg72128_remove(struct i2c_client *client)
{
	struct zlg_device *dev = i2c_get_clientdata(client);

	/* 停止轮询后才能释放输入设备。 */
	cancel_delayed_work_sync(&dev->poll);
	misc_deregister(&dev->display);
	input_unregister_device(dev->keyboard);
	i2c_set_clientdata(client, NULL);
	dev->registered = false;
	return 0;
}

static const struct i2c_device_id zlg72128_ids[] = {
	{ DRIVER_NAME, 0 },
	{ }
};

static struct i2c_driver zlg72128_driver = {
	.probe = zlg72128_probe,
	.remove = zlg72128_remove,
	.driver = {
		.owner = THIS_MODULE,
		.name = DRIVER_NAME,
	},
	.id_table = zlg72128_ids,
};

module_i2c_driver(zlg72128_driver);
MODULE_LICENSE("GPL");
MODULE_AUTHOR("mengfy1995@hotmail.com");
