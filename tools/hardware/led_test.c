#include <hal/led.h>
#include <stdio.h>
#include <unistd.h>

/* main：执行本程序或测试程序的入口流程。 */
int main(void)
{
	const enum led_color colors[] = { LED_RED, LED_GREEN, LED_BLUE };
	size_t i = 0;
	bool on = true;
	struct led_device dev;

	if (led_open(&dev) < 0) {
		perror("led_open");
		return 1;
	}
	while (led_set(&dev, colors[i], on) == 0) {
		sleep(1);
		if (!on)
			i = (i + 1) % (sizeof(colors) / sizeof(colors[0]));
		on = !on;
	}
	perror("led_set");
	led_close(&dev);
	return 1;
}
