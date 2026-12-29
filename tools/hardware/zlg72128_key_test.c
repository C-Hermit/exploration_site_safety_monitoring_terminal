#include <hal/zlg72128.h>
#include <stdio.h>
#include <unistd.h>

/* main：执行本程序或测试程序的入口流程。 */
int main(int argc, char **argv)
{
	struct zlg_key key;
	int keypad, display, status = 1;

	keypad = zlg_keypad_open(argc > 1 ? argv[1] : NULL);
	if (keypad < 0) {
		perror("zlg_keypad_open");
		return 1;
	}
	display = zlg_display_open();
	if (display < 0) {
		perror("zlg_display_open");
		close(keypad);
		return 1;
	}
	for (;;) {
		if (zlg_read_key(keypad, &key) < 0) {
			perror("zlg_read_key");
			break;
		}
		printf("key %u %s\n", key.code, key.pressed ? "Press" : "Release");
		if (!key.pressed || !key.symbol)
			continue;
		if (key.symbol == '#') {
			status = 0;
			break;
		}
		if (key.symbol == '*') {
			puts("ok!!!!!");
			continue;
		}
		if (zlg_display_char(display, key.symbol) < 0) {
			perror("zlg_display_char");
			break;
		}
	}
	close(display);
	close(keypad);
	return status;
}
