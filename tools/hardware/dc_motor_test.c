/* 电机单项测试，沿用随板示例 0/1 方向和 2/3 停机、调速命令。 */
#include <fcntl.h>
#include <stdio.h>
#include <sys/ioctl.h>
#include <unistd.h>
#include <uapi/dc_motor_ioctl.h>

/* main：执行本程序或测试程序的入口流程。 */
int main(void)
{
	int fd, cmd, rate, result;
	puts("DC motor test (D12/D13)");
	fd = open("/dev/dc_motor", O_RDWR);
	if (fd < 0) {
		perror("open /dev/dc_motor");
		return 1;
	}
	for (;;) {
		puts("0/1: direction, 2: stop, 3: set rate, q: quit");
		if (scanf("%d", &cmd) != 1)
			break;
		if (cmd == 0 || cmd == 1) {
			result = ioctl(fd, DC_MOTOR_ON, 0UL);
			if (result == 0)
				result = ioctl(fd, DC_MOTOR_DIR, &cmd);
		} else if (cmd == 2) {
			result = ioctl(fd, DC_MOTOR_OFF, 0UL);
		} else if (cmd == 3) {
			puts("Rate (0-255):");
			if (scanf("%d", &rate) != 1)
				break;
			if (rate < 0 || rate > 255)
				continue;
			result = ioctl(fd, DC_MOTOR_RATE, &rate);
		} else {
			continue;
		}
		if (result < 0) {
			perror("dc_motor ioctl");
			ioctl(fd, DC_MOTOR_OFF, 0UL);
			close(fd);
			return 1;
		}
	}
	result = ioctl(fd, DC_MOTOR_OFF, 0UL);
	close(fd);
	return result < 0;
}
