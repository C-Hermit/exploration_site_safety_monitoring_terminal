#ifndef TERMINAL_NETWORK_H
#define TERMINAL_NETWORK_H

#include "core/terminal.h"
#include "platform/platform_config.h"
#include <stddef.h>

/* 建立带超时控制的 TCP 平台连接。 */
int connect_server(const struct platform_config *server);
/* 记录一次平台网络事件。 */
void network_event(struct terminal *t, int error, const char *fmt, ...)
	__attribute__((format(printf, 3, 4)));
/* 记录一次受限频率的平台网络失败。 */
void network_failure(struct terminal *t, struct log_limit *limit, int error,
		     const char *fmt, ...) __attribute__((format(printf, 4, 5)));
/* 判断当前平台会话是否应当退出。 */
bool session_ended(struct terminal *t);
/* 循环发送完整的网络缓冲区。 */
bool send_all(int fd, const void *data, size_t length);

#endif
