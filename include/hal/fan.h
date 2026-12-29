#ifndef TERMINAL_FAN_H
#define TERMINAL_FAN_H

#define FAN_DEFAULT_DEVICE "/dev/dc_motor"
#define FAN_DEFAULT_RATE 200

/* rate 为 DAC 给定值，0 表示停机，1~255 表示以固定方向通风。 */
/* 打开风扇设备并先执行停机。 */
int fan_open(const char *path);
/* 设置风扇方向和转速给定值。 */
int fan_set_rate(int fd, int rate);
/* 停机并关闭风扇设备。 */
void fan_close(int fd);

#endif
