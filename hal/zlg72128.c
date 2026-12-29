#include <hal/zlg72128.h>
#include <uapi/zlg72128_ioctl.h>
#include <fcntl.h>
#include <linux/input.h>
#include <string.h>
#include <sys/ioctl.h>
#include "device_read.h"

/* key_symbol：将键盘事件编码转换为逻辑键符号。 */
static char key_symbol(unsigned int code)
{
	static const char labels[] = {
		[0x03] = '0', [0xf7] = '1', [0xfb] = '2', [0xfd] = '3',
		[0x14] = '4', [0x13] = '5', [0x12] = '6', [0x0c] = '7',
		[0x0b] = '8', [0x0a] = '9', [0xfe] = 'A', [0x11] = 'B',
		[0x09] = 'C', [0x1d] = 'D', [0x01] = 'D',
		[0x02] = '#', [0x04] = '*'
	};
	return code < sizeof(labels) ? labels[code] : 0;
}

int zlg_keypad_open(const char *path)
{
	return open(path ? path : "/dev/input/event4", O_RDONLY);
}

int zlg_keypad_open_nonblocking(const char *path)
{
	return open(path ? path : "/dev/input/event4", O_RDONLY | O_NONBLOCK);
}

int zlg_read_key(int fd, struct zlg_key *key)
{
	struct input_event event;

	if (!key) {
		errno = EINVAL;
		return -1;
	}
	do {
		if (device_read_record(fd, &event, sizeof(event)) < 0)
			return -1;
	} while (event.type != EV_KEY || (event.value != 0 && event.value != 1));

	key->code = event.code;
	key->symbol = key_symbol(event.code);
	key->pressed = event.value == 1;
	return 0;
}

int zlg_display_open(void)
{
	return open("/dev/zlg72128-0", O_RDONLY);
}

static int segment_code(char symbol)
{
	static const unsigned char segments[] = {
		0x3f, 0x06, 0x5b, 0x4f, 0x66, 0x6d, 0x7d, 0x07,
		0x7f, 0x6f, 0x77, 0x7c, 0x39, 0x5e
	};
	int index;

	if (symbol == ' ')
		return 0x00; /* 空位也要写入，清除上一页留在该位的段码。 */
	if (symbol == '-')
		return 0x40;
	if (symbol >= '0' && symbol <= '9')
		index = symbol - '0';
	else if (symbol >= 'A' && symbol <= 'D')
		index = 10 + symbol - 'A';
	else {
		errno = EINVAL;
		return -1;
	}
	return segments[index];
}

int zlg_display_char(int fd, char symbol)
{
	int code = segment_code(symbol);
	if (code < 0)
		return -1;
	return ioctl(fd, ZLG72128_DIGITRON_DISP_NUM, (unsigned long)code);
}

int zlg_display_frame(int fd, const char *digits, bool reverse)
{
	struct zlg72128_frame frame;
	int i;

	if (!digits || strlen(digits) != ZLG72128_DIGITS) {
		errno = EINVAL;
		return -1;
	}
	/* 先检查整页，避免前半页已写入后才发现非法字符。 */
	for (i = 0; i < ZLG72128_DIGITS; ++i) {
		int code = segment_code(digits[i]);
		if (code < 0)
			return -1;
		frame.segments[reverse ? ZLG72128_DIGITS - 1 - i : i] = code;
	}
	if (ioctl(fd, ZLG72128_DISPLAY_FRAME, &frame) == 0)
		return 0;
	if (errno != ENOTTY)
		return -1;

	/* 旧驱动将新字符放到寄存器 0，故从末位开始移入。 */
	for (i = ZLG72128_DIGITS - 1; i >= 0; --i)
		if (ioctl(fd, ZLG72128_DIGITRON_DISP_NUM, (unsigned long)frame.segments[i]) < 0)
			return -1;
	return 1;
}
