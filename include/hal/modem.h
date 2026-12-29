#ifndef HAL_MODEM_H
#define HAL_MODEM_H

#include <stddef.h>

/* Open a dedicated 115200 8N1 AT or NMEA serial port. */
/* 打开并初始化 AT 或 NMEA 串口。 */
int modem_open(const char *port);

/* Wait for ATD acceptance. This does not mean the call was answered. */
/* 执行一次拨号并等待模块接受 ATD。 */
int modem_dial(const char *port, const char *phone);
/* detail 只返回已知响应或操作阶段，不返回可能带有完整号码的串口回显。 */
/* 执行拨号并返回不含敏感回显的状态说明。 */
int modem_dial_status(const char *port, const char *phone, const char **detail);

/* 固定的移远 GNSS 指令。配置只读，只有 GNSS_ON 会请求启动模块。 */
enum gnss_op { GNSS_STATE, GNSS_ON, GNSS_OUTPUT, GNSS_NMEA };
/* 执行一次 GNSS AT 配置操作。 */
int modem_gnss(const char *port, enum gnss_op op, char *answer, size_t size);

#endif
