/* 本机检查应用发给驱动的指令和 LED 文件写入。整个测试不访问开发板。 */
#define _GNU_SOURCE
#undef NDEBUG
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <unistd.h>
#include <linux/input.h>
#include <hal/fan.h>
#include <hal/beep.h>
#include <hal/led.h>
#include <hal/zlg72128.h>
#include <uapi/dc_motor_ioctl.h>
#include <uapi/zlg72128_ioctl.h>

static unsigned long calls[20];
static int count, fail_rate, direction, rate;
static struct zlg72128_frame screen;
static int screen_error;

/* 只有这个测试目标将 ioctl 替换为记录函数。 */
#ifdef __GLIBC__
int mock_ioctl(int fd, unsigned long cmd, ...)
#else
int mock_ioctl(int fd, int cmd, ...)
#endif
{
	va_list args;
	assert(fd >= 0 && count < 20);
	calls[count++] = cmd;
	va_start(args, cmd);
	if (cmd == BEEP_SET_HZ)
		rate = *va_arg(args, int *);
	if (cmd == DC_MOTOR_DIR)
		direction = *va_arg(args, int *);
	if (cmd == DC_MOTOR_RATE)
		rate = *va_arg(args, int *);
	if (cmd == ZLG72128_DISPLAY_FRAME && !screen_error)
		screen = *va_arg(args, struct zlg72128_frame *);
	if (cmd == ZLG72128_DIGITRON_DISP_NUM) {
		memmove(screen.segments + 1, screen.segments, ZLG72128_DIGITS - 1);
		screen.segments[0] = va_arg(args, unsigned long);
	}
	va_end(args);
	if (cmd == ZLG72128_DISPLAY_FRAME && screen_error) {
		errno = screen_error;
		return -1;
	}
	if (cmd == DC_MOTOR_RATE && fail_rate) {
		errno = EIO;
		return -1;
	}
	return 0;
}

static void fan_commands(void)
{
	int fd = fan_open("/dev/null");
	assert(fd >= 0 && count == 1 && calls[0] == DC_MOTOR_OFF);
	direction = -1;
	assert(!fan_set_rate(fd, 180));
	assert(count == 4 && calls[1] == DC_MOTOR_ON && calls[2] == DC_MOTOR_DIR);
	assert(direction == 0 && calls[3] == DC_MOTOR_RATE && rate == 180);
	assert(!fan_set_rate(fd, 0) && calls[4] == DC_MOTOR_OFF);
	assert(fan_set_rate(fd, 256) < 0 && count == 5);
	fail_rate = 1;
	assert(fan_set_rate(fd, 200) < 0 && errno == EIO);
	assert(count == 9 && calls[8] == DC_MOTOR_OFF);
	fan_close(fd);
	assert(count == 10 && calls[9] == DC_MOTOR_OFF);
}

static void display_frames(void)
{
	const unsigned char missing[] = {0x3f,0x06,0,0,0,0,0,0};
	const unsigned char alcohol[] = {0x3f,0x5b,0,0,0,0x66,0x6d,0x7d};
	const unsigned char zero[] = {0x3f,0x4f,0,0,0,0,0,0x3f};
	const unsigned char negative[] = {0x06,0x4f,0,0x40,0x06,0x3f,0x3f,0x3f};
	int i;

	count = 0;
	memset(&screen, 0xff, sizeof(screen));
	assert(zlg_display_frame(1, "01      ", false) == 0);
	assert(count == 1 && !memcmp(screen.segments, missing, sizeof(missing)));
	assert(zlg_display_frame(1, "02   456", false) == 0);
	assert(count == 2 && !memcmp(screen.segments, alcohol, sizeof(alcohol)));
	assert(zlg_display_frame(1, "02   456", true) == 0);
	for (i = 0; i < ZLG72128_DIGITS; ++i)
		assert(screen.segments[i] == alcohol[ZLG72128_DIGITS - i - 1]);
	assert(zlg_display_frame(1, "0200", false) < 0);
	assert(zlg_display_frame(1, "0200045?", false) < 0 && count == 3);
	screen_error = EIO;
	assert(zlg_display_frame(1, "01      ", false) < 0 && count == 4);
	screen_error = ENOTTY; /* 旧版驱动才能退回逐位写，I²C 故障不得误走兼容路径。 */
	assert(zlg_display_frame(1, "01      ", false) == 1);
	assert(count == 13 && !memcmp(screen.segments, missing, sizeof(missing)));
	screen_error = 0;
	/* 从长值切到有效零值再切到缺测，所有不用的段都应熄灭。 */
	assert(zlg_display_frame(1, "13 -1000", false) == 0);
	assert(!memcmp(screen.segments, negative, sizeof(negative)));
	assert(zlg_display_frame(1, "03     0", false) == 0);
	assert(!memcmp(screen.segments, zero, sizeof(zero)));
	assert(zlg_display_frame(1, "01      ", false) == 0);
	assert(!memcmp(screen.segments, missing, sizeof(missing)));
	assert(zlg_display_frame(1, "01      ", true) == 0);
	for (i = 0; i < ZLG72128_DIGITS; ++i)
		assert(screen.segments[i] == missing[ZLG72128_DIGITS - i - 1]);
}

static void sysfs_leds(void)
{
	struct led_device dev;
	char base[] = "test-led-XXXXXX";
	char dir[64], path[80];
	int i, j;

	assert(mkdtemp(base));
	for (i = 0; i < LED_COUNT; ++i) {
		int fd;
		snprintf(dir, sizeof(dir), "%s/led%d", base, i + 1);
		assert(mkdir(dir, 0700) == 0);
		snprintf(path, sizeof(path), "%s/brightness", dir);
		fd = open(path, O_CREAT | O_WRONLY, 0600);
		assert(fd >= 0 && write(fd, "0\n", 2) == 2);
		close(fd);
	}
	assert(!led_open_sysfs(&dev, base) && dev.sysfs);
	for (i = 0; i < LED_COUNT; ++i) {
		assert(!led_set(&dev, i, true));
		for (j = 0; j < LED_COUNT; ++j) {
			int fd;
			char value;
			snprintf(path, sizeof(path), "%s/led%d/brightness", base, j + 1);
			fd = open(path, O_RDONLY);
			assert(fd >= 0 && read(fd, &value, 1) == 1);
			assert(value == (i == j ? '1' : '0'));
			close(fd);
		}
		assert(!led_set(&dev, i, false));
	}
	led_close(&dev);
	for (i = 0; i < LED_COUNT; ++i) {
		snprintf(dir, sizeof(dir), "%s/led%d", base, i + 1);
		snprintf(path, sizeof(path), "%s/brightness", dir);
		assert(unlink(path) == 0 && rmdir(dir) == 0);
	}
	assert(rmdir(base) == 0);
}

/* 复现 ZLG72128 驱动送到 event4 的键码和松开事件。 */
static void keypad_digits(void)
{
	static const int codes[] = { 0x03, 0xf7, 0xfb, 0xfd, 0x14, 0x13, 0x12, 0x0c, 0x0b, 0x0a };
	int fds[2];
	assert(pipe(fds) == 0);
	for (int i = 0; i < 10; ++i) {
		struct zlg_key key;
		struct input_event e = { .type = EV_KEY, .code = codes[i] };
		for (int down = 1; down >= 0; --down) {
			e.value = down;
			assert(write(fds[1], &e, sizeof(e)) == (ssize_t)sizeof(e));
			assert(zlg_read_key(fds[0], &key) == 0);
			assert(key.symbol == '0' + i && key.pressed == down);
		}
	}
	close(fds[0]);
	close(fds[1]);
}

int main(void)
{
	keypad_digits();
	fan_commands();
	count = 0;
	assert(!beep_set_hz(1, BEEP_DEFAULT_HZ) && count == 1 && calls[0] == BEEP_SET_HZ && rate == 3200);
	assert(beep_set_hz(1, 99) < 0 && errno == EINVAL);
	assert(beep_set_hz(1, 4001) < 0 && errno == EINVAL && count == 1);
	assert(!beep_set_enabled(1, true) && calls[1] == BEEP_ON);
	assert(!beep_set_enabled(1, false) && calls[2] == BEEP_OFF);
	display_frames();
	sysfs_leds();
	puts("Buzzer, DC motor, ZLG72128 frames and RGB sysfs tests passed");
	return 0;
}
