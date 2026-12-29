#include <hal/led.h>
#include <uapi/led_ioctl.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <sys/ioctl.h>
#include <unistd.h>

/* led_close：关闭 LED 设备并释放文件描述符。 */
void led_close(struct led_device *dev)
{
	int i;
	for (i = 0; i < LED_COUNT; i++) {
		if (dev->fd[i] >= 0)
			close(dev->fd[i]);
		dev->fd[i] = -1;
	}
}

int led_open_sysfs(struct led_device *dev, const char *root)
{
	/* 对应随板 arch/arm/plat-s5p6818/fs6818/device.c 中的 GPIOA28、E13、B12。 */
#ifdef CONFIG_FS6818B
	static const int index[LED_COUNT] = {4, 3, 2};
#else
	static const int index[LED_COUNT] = {1, 2, 3};
#endif
	char path[PATH_MAX];
	int i;

	*dev = (struct led_device){ .sysfs = true, .fd = {-1, -1, -1} };
	for (i = 0; i < LED_COUNT; i++) {
		if (snprintf(path, sizeof(path), "%s/led%d/brightness", root, index[i]) >=
		    (int)sizeof(path)) {
			errno = ENAMETOOLONG;
			goto fail;
		}
		dev->fd[i] = open(path, O_WRONLY);
		if (dev->fd[i] < 0)
			goto fail;
	}
	return 0;
fail:
	{
		int error = errno;
		led_close(dev);
		errno = error;
		return -1;
	}
}

int led_open(struct led_device *dev)
{
	int error;

	/* GPIO 已由 leds-gpio 注册时直接使用，避免第二个驱动重复申请同一组引脚。 */
	if (led_open_sysfs(dev, "/sys/class/leds") == 0)
		return 0;
	error = errno;
	dev->sysfs = false;
	dev->fd[0] = open("/dev/led", O_RDWR);
	if (dev->fd[0] >= 0)
		return 0;
	if (errno == ENOENT)
		errno = error;
	return -1;
}

int led_set(struct led_device *dev, enum led_color color, bool enabled)
{
	static const int ids[LED_COUNT] = { RED_LED, GREEN_LED, BLUE_LED };
	int id;

	if ((unsigned int)color >= LED_COUNT) {
		errno = EINVAL;
		return -1;
	}
	if (dev->sysfs) {
		int fd = dev->fd[color];
		ssize_t n;

		/* 每次从偏移 0 写入。有效电平由内核 LED 类驱动转换。 */
		if (lseek(fd, 0, SEEK_SET) < 0)
			return -1;
		n = write(fd, enabled ? "1\n" : "0\n", 2);
		if (n == 2)
			return 0;
		if (n >= 0)
			errno = EIO;
		return -1;
	}
	id = ids[color];
	return ioctl(dev->fd[0], enabled ? LED_ON : LED_OFF, &id);
}
