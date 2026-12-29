#ifndef HAL_RELAY_H
#define HAL_RELAY_H

#include <stdbool.h>

/* Active-high, preconfigured Linux GPIO value file. */
/* 通过值文件设置继电器开关。 */
int relay_set(const char *path, bool on);

/* Keep the character device open for the entire control session. */
/* 打开继电器字符设备。 */
int relay_open(const char *device);
/* 设置已打开继电器的开关状态。 */
int relay_control(int fd, bool on);
/* 读取已打开继电器的当前状态。 */
int relay_state(int fd);

#endif
