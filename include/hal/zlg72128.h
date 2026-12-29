#ifndef HAL_ZLG72128_H
#define HAL_ZLG72128_H

#include <stdbool.h>

struct zlg_key {
	unsigned int code;
	char symbol; /* 0 if the key has no label in the board layout */
	bool pressed;
};

/* Pass NULL for the default input device. */
/* 打开键盘输入设备。 */
int zlg_keypad_open(const char *path);
/* 以非阻塞模式打开键盘输入设备。 */
int zlg_keypad_open_nonblocking(const char *path);
/* 读取并转换一个键盘事件。 */
int zlg_read_key(int fd, struct zlg_key *key);
/* 打开 ZLG72128 数码管设备。 */
int zlg_display_open(void);
/* 显示一个数码管字符。 */
int zlg_display_char(int fd, char symbol);
/* 八位字符串中的空格熄灭对应位置。成功返回 0，旧驱动只能逐位写时返回 1，失败返回 -1。 */
/* 向数码管写入完整显示帧。 */
int zlg_display_frame(int fd, const char *digits, bool reverse);

#endif
