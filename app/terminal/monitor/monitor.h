#ifndef TERMINAL_MONITOR_H
#define TERMINAL_MONITOR_H

#include "core/terminal.h"

struct terminal;
/* 运行采样、报警、执行器和状态发布主循环。 */
void *monitor_worker(void *arg);
/* 提交一次短时风扇试转请求。 */
void request_fan_test(struct terminal *t);
/* 提交一次短时蜂鸣器试鸣请求。 */
void request_beep_test(struct terminal *t);

#endif
