#include "core/terminal.h"
#include "core/log.h"
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

static pthread_once_t clock_once = PTHREAD_ONCE_INIT;
static int64_t start_ms;

/* mark_start：记录日志时钟的单调起始时间。 */
static void mark_start(void)
{
	start_ms = now_ms();
}

/* 使用单调时钟，未校时的开发板也能准确比较事件间隔。
 * 按整行锁住 stdout，调用处须先释放终端状态锁，避免串口拖住其他线程。
 */
void log_write(const char *level, const char *module, int error, const char *fmt, ...)
{
	int saved = errno;
	int64_t elapsed;
	va_list args;

	pthread_once(&clock_once, mark_start);
	flockfile(stdout);
	elapsed = now_ms() - start_ms;
	fprintf(stdout, "[+%lld.%03ds][%s][%s] ", (long long)(elapsed / 1000),
		(int)(elapsed % 1000), level, module);
	va_start(args, fmt);
	vfprintf(stdout, fmt, args);
	va_end(args);
	if (error)
		fprintf(stdout, " (errno=%d %s)", error, strerror(error));
	fputc('\n', stdout);
	funlockfile(stdout);
	errno = saved;
}

/* log_due：判断同一类重复日志是否已经到达再次输出时间。 */
bool log_due(struct log_limit *limit, int reason)
{
	int64_t now = now_ms();

	if (limit->reason == reason && now < limit->next)
		return false;
	limit->reason = reason;
	limit->next = now + 30000;
	return true;
}
