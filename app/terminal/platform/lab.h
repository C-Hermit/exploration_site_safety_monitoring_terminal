#ifndef TERMINAL_LAB_H
#define TERMINAL_LAB_H
#include "core/snapshot.h"
struct terminal;
/* 运行文本联调平台会话循环。 */
void *lab_worker(void *arg);
/* 建立文本联调平台的轨迹上传会话。 */
int lab_begin_path(const struct terminal *t);
/* 向文本联调平台发送一个轨迹点。 */
bool lab_send_point(int fd, const struct position *point);
/* 发送轨迹结束消息并校验点数确认。 */
bool lab_end_path(int fd, unsigned int count);
#endif
