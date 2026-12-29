#include <hal/beep.h>
#include <errno.h>
#include <fcntl.h>
#include <sys/ioctl.h>

/* beep_open：打开蜂鸣器设备文件。 */
int beep_open(void)
{
	return open("/dev/beep", O_RDWR);
}

/* beep_set_enabled：设置蜂鸣器开关状态。 */
int beep_set_enabled(int fd, bool enabled)
{
	return ioctl(fd, enabled ? BEEP_ON : BEEP_OFF, 0UL);
}

/* beep_set_hz：向蜂鸣器驱动设置频率。 */
int beep_set_hz(int fd, int hz)
{
	if (hz < BEEP_MIN_HZ || hz > BEEP_MAX_HZ) {
		errno = EINVAL;
		return -1;
	}
	return ioctl(fd, BEEP_SET_HZ, &hz);
}

/* beep_set_delay：使用旧版驱动接口设置蜂鸣器半周期 tick 参数。 */
int beep_set_delay(int fd, int ticks)
{
	if (ticks < 0 || ticks > 100) {
		errno = EINVAL;
		return -1;
	}
	return ioctl(fd, BEEP_SET_FREQUENCY, &ticks);
}
