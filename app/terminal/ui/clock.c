#define _GNU_SOURCE
#include "ui/ui.h"
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

static const char utc_format[] = "%Y-%m-%d %H:%M:%S";

static void show_utc(void)
{
	time_t now = time(NULL);
	struct tm utc;
	char text[20];

	if (now == (time_t)-1 || !gmtime_r(&now, &utc) ||
	    !strftime(text, sizeof(text), utc_format, &utc))
		log_error("时钟", "无法读取当前系统 UTC");
	else
		printf("%s UTC\n", text);
}

/* 只接受完整的 UTC 日期时间，不允许相对时间或额外的 date 选项。 */
static bool parse_utc(const char *value, char utc[20])
{
	struct tm tm = {0};
	char actual[20];
	const char *end;
	size_t n = strlen(value);

	if (n == 21 && (*value == '"' || *value == '\'') && value[n - 1] == *value) {
		value++;
		n -= 2;
	}
	if (n != 19)
		return false;
	memcpy(utc, value, n);
	utc[n] = '\0';
	end = strptime(utc, utc_format, &tm);
	/* 反向格式化也会拒绝被 timegm 归一化的无效日期，例如 2 月 30 日。 */
	return end && !*end && tm.tm_year >= 70 && timegm(&tm) != (time_t)-1 &&
	       strftime(actual, sizeof(actual), utc_format, &tm) == n && !strcmp(utc, actual);
}

#if defined(TERMINAL_BOARD) && defined(__linux__) && defined(__arm__)
static void set_utc(char *utc)
{
	char *const argv[] = { "busybox", "date", "-u", "-s", utc, "+%Y-%m-%d %H:%M:%S UTC", NULL };
	pid_t pid = fork(), waited;
	int status;

	if (pid < 0) {
		log_fail("时钟", errno, "无法启动 date");
		return;
	}
	if (!pid) {
		/* 不经 shell、不查找 PATH；execv 成功时不会继续试下一个路径。 */
		execv("/bin/date", argv + 1);
		execv("/usr/bin/date", argv + 1);
		execv("/bin/busybox", argv);
		_exit(127);
	}
	do {
		waited = waitpid(pid, &status, 0);
	} while (waited < 0 && errno == EINTR);
	if (waited < 0)
		log_fail("时钟", errno, "等待 date 失败");
	else if (!WIFEXITED(status))
		log_error("时钟", "date 异常终止");
	else if (WEXITSTATUS(status) == 127)
		log_error("时钟", "无法执行系统 date 或 BusyBox date");
	else if (WEXITSTATUS(status))
		log_error("时钟", "校时失败（date 退出码 %d），请核对系统工具和校时权限", WEXITSTATUS(status));
	else
		log_info("时钟", "系统 UTC 已设置为 %s", utc);
}
#endif

void clock_command(bool demo, char *args)
{
	const char *sep = " \t";
	char *rest, *option = args ? strtok_r(args, sep, &rest) : NULL;
	char utc[20];

	if (option && !strcmp(option, "-u")) {
		option = strtok_r(NULL, sep, &rest);
		if (!option) {
			show_utc();
			return;
		}
		if (!strcmp(option, "-s")) {
			if (!rest || !parse_utc(rest + strspn(rest, sep), utc))
				log_error("时钟", "无效的 UTC 时间，请使用 YYYY-MM-DD HH:MM:SS");
			else if (demo)
				log_warn("时钟", "模拟模式不修改系统时钟");
#if defined(TERMINAL_BOARD) && defined(__linux__) && defined(__arm__)
			else
				set_utc(utc);
#else
			else
				log_warn("时钟", "仅板端版本可以修改系统时钟");
#endif
			return;
		}
	}
	log_error("时钟", "用法 date -u 或 date -u -s \"YYYY-MM-DD HH:MM:SS\"");
}
