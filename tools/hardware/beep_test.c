#include <hal/beep.h>
#include <stdio.h>
#include <unistd.h>

/* main：执行本程序或测试程序的入口流程。 */
int main(void)
{
	int fd, command, ticks, result;

	puts("Beep test: please switch D15");
	fd = beep_open();
	if (fd < 0) {
		perror("beep_open");
		return 1;
	}
	for (;;) {
		puts("0: off, 1: on, 2: set delay and start");
		if (scanf("%d", &command) != 1)
			break;
		if (command == 2) {
			puts("Toggle delay (0-100 ticks):");
			if (scanf("%d", &ticks) != 1)
				break;
			result = beep_set_delay(fd, ticks);
		} else if (command == 0 || command == 1) {
			result = beep_set_enabled(fd, command == 1);
		} else {
			continue;
		}
		if (result < 0) {
			perror("beep control");
			close(fd);
			return 1;
		}
	}
	close(fd);
	return 0;
}
