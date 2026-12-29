#ifndef HAL_LED_H
#define HAL_LED_H

#include <stdbool.h>

enum led_color { LED_RED, LED_GREEN, LED_BLUE, LED_COUNT };

/* 内核 leds-gpio 使用每色一个 brightness 文件，旧版字符驱动共享一个 fd。 */
struct led_device {
	bool sysfs;
	int fd[LED_COUNT];
};

/* 打开优先级最高的 LED 接口。 */
int led_open(struct led_device *dev);
/* 打开 sysfs LED 颜色通道。 */
int led_open_sysfs(struct led_device *dev, const char *root);
/* 设置一个 LED 颜色通道的亮灭状态。 */
int led_set(struct led_device *dev, enum led_color color, bool enabled);
/* 关闭 LED 设备并释放文件描述符。 */
void led_close(struct led_device *dev);

#endif
