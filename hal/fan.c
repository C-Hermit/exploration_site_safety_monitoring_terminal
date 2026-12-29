#include <hal/fan.h>
#include <uapi/dc_motor_ioctl.h>
#include <errno.h>
#include <fcntl.h>
#include <sys/ioctl.h>
#include <unistd.h>

/* fan_open：打开风扇设备并先执行停机。 */
int fan_open(const char *path)
{
	int fd = open(path, O_RDWR);

	/* 打开后先确认停机。兼容直接使用随板原版驱动的开发板。 */
	if (fd >= 0 && ioctl(fd, DC_MOTOR_OFF, 0UL) < 0) {
		int error = errno;
		close(fd);
		errno = error;
		return -1;
	}
	return fd;
}

int fan_set_rate(int fd, int rate)
{
	int direction = 0;

	if (rate < 0 || rate > 255) {
		errno = EINVAL;
		return -1;
	}
	if (!rate)
		return ioctl(fd, DC_MOTOR_OFF, 0UL);

	/* 原版驱动的初始速率为 0。只发 ON 可能不会转，还需明确方向和非零速率。 */
	if (ioctl(fd, DC_MOTOR_ON, 0UL) < 0 ||
	    ioctl(fd, DC_MOTOR_DIR, &direction) < 0 ||
	    ioctl(fd, DC_MOTOR_RATE, &rate) < 0) {
		int error = errno;
		ioctl(fd, DC_MOTOR_OFF, 0UL);
		errno = error;
		return -1;
	}
	return 0;
}

void fan_close(int fd)
{
	if (fd >= 0) {
		ioctl(fd, DC_MOTOR_OFF, 0UL);
		close(fd);
	}
}
