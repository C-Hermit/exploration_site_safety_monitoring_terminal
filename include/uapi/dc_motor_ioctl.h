#ifndef TERMINAL_DC_MOTOR_IOCTL_H
#define TERMINAL_DC_MOTOR_IOCTL_H

#include <linux/ioctl.h>

/* 保持随板 dc_motor_driver 的 ioctl 编号。方向和 DAC 给定值均传 int 指针。 */
#define DC_MOTOR_ON   _IO('D', 0)
#define DC_MOTOR_OFF  _IO('D', 1)
#define DC_MOTOR_DIR  _IOW('D', 2, int)
#define DC_MOTOR_RATE _IOW('D', 3, int)

#endif
