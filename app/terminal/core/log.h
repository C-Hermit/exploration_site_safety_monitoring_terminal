#ifndef TERMINAL_LOG_H
#define TERMINAL_LOG_H

#include <stdbool.h>
#include <stdint.h>

/* 全部运行日志走同一串口输出。error 为失败当时保存的 errno，业务错误填 0。 */
/* 以统一格式写入一行运行日志。 */
void log_write(const char *level, const char *module, int error, const char *fmt, ...)
	__attribute__((format(printf, 4, 5)));

#define log_info(module, ...)  log_write("INFO",  module, 0, __VA_ARGS__)
#define log_warn(module, ...)  log_write("WARN",  module, 0, __VA_ARGS__)
#define log_error(module, ...) log_write("ERROR", module, 0, __VA_ARGS__)
#define log_fail(module, err, ...) log_write("ERROR", module, err, __VA_ARGS__)

/* 每个反复重试的操作由所属线程单独计时，恢复后清零。 */
struct log_limit {
	int reason;
	int64_t next;
};
/* 判断某类重复日志是否到达再次输出时间。 */
bool log_due(struct log_limit *limit, int reason);

#endif
