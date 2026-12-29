#include <hal/relay.h>
#include <uapi/relay_ioctl.h>
#include <errno.h>
#include <fcntl.h>
#include <sys/ioctl.h>
#include <unistd.h>

/* relay_open：打开继电器设备。 */
int relay_open(const char *device)
{
	return open(device, O_RDWR);
}

/* relay_control：设置继电器开关状态。 */
int relay_control(int fd, bool on)
{
	return ioctl(fd, on ? RELAY_ON : RELAY_OFF, 0UL);
}

/* relay_state：读取继电器当前状态。 */
int relay_state(int fd)
{
	int state;
	if (ioctl(fd, RELAY_STATE, &state) < 0)
		return -1;
	return !!state;
}

/* relay_set：打开继电器并设置目标状态。 */
int relay_set(const char *path, bool on)
{
	int fd = open(path, O_WRONLY);
	ssize_t n;
	if (fd < 0)
		return -1;
	n = write(fd, on ? "1" : "0", 1);
	if (n != 1) {
		int error = n < 0 ? errno : EIO;
		close(fd);
		errno = error;
		return -1;
	}
	return close(fd);
}
