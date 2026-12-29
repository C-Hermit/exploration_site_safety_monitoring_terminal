#ifndef TERMINAL_DATA_H
#define TERMINAL_DATA_H

#include "core/terminal.h"

/* 数据拨号经过 GobiNet，语音和 GPS 仍由各自的串口线程处理。 */
/* 管理本程序启动的 4G 连接工具生命周期。 */
void *data_worker(void *arg);
/* 提交 4G 数据连接的启动、停止或查询请求。 */
void data_command(struct terminal *t, const char *action, const char *apn);
/* 校验 APN 的字符和长度限制。 */
bool valid_apn(const char *name);

#endif
