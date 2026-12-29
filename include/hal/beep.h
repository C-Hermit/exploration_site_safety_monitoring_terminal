#ifndef HAL_BEEP_H
#define HAL_BEEP_H

#include <stdbool.h>
#include <uapi/beep_ioctl.h>

/* 打开蜂鸣器设备文件。 */
int beep_open(void);
/* 设置蜂鸣器开关状态。 */
int beep_set_enabled(int fd, bool enabled);
/* 只调节频率，开关状态不变。 */
/* 设置蜂鸣器频率并保持当前开关状态。 */
int beep_set_hz(int fd, int hz);
/* The driver starts the buzzer when the toggle delay is set. */
/* 使用旧版驱动接口设置半周期 tick 参数。 */
int beep_set_delay(int fd, int ticks);

#endif
