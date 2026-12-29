/* 平台配置、连接和协议选择。主线程验证新配置，平台线程在两次连接之间切换。 */
#include "platform/network.h"
#include "platform/platform_config.h"
#include "platform/v21/v21.h"
#include "platform/lab.h"
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#define DEMO_V21_PORT "15343"
#define EXAMPLE_ID "091111222201"

/* 手机号与终端号均按 12 位 BCD 编码，11 位手机号左补零。 */
static bool bcd_identity(uint8_t *out, const char *text, bool sim)
{
	size_t i, len = strlen(text);
	if ((len != 12 && !(sim && len == 11)) || strspn(text, "0123456789") != len)
		return false;
	memset(out, 0, 6);
	for (i = 12 - len; i < 12; ++i)
		out[i / 2] |= (*text++ - '0') << (i % 2 ? 0 : 4);
	return true;
}

/* prepare_platform：根据应用配置生成平台连接配置。 */
bool prepare_platform(const struct settings *s, bool demo, struct platform_config *platform)
{
	const char *protocol = setting(s, PLATFORM_PROTOCOL);
	const char *ip = setting(s, PLATFORM_IP);
	const char *port = setting(s, PLATFORM_PORT);
	const char *phone = setting(s, TERMINAL_PHONE);
	const char *id = setting(s, TERMINAL_ID);

	memset(platform, 0, sizeof(*platform));
	platform->v21 = !protocol || !strcmp(protocol, "v21");
	/* 实板 V2.1 必须显式配置地址和端口，不预置任何部署信息。 */
	if (demo || !platform->v21) {
		if (!ip)
			ip = "127.0.0.1";
		if (!port)
			port = platform->v21 ? DEMO_V21_PORT : "9090";
	}
	/* IP 和端口已通过串口或配置文件的逐项校验。 */
	if (ip)
		strcpy(platform->ip, ip);
	if (port)
		platform->port = (uint16_t)atoi(port);
	if (demo && strcmp(ip, "127.0.0.1")) {
		log_error("平台", "模拟模式仅允许连接 127.0.0.1");
		return false;
	}
	if (platform->v21) {
		if (!ip || !port)
			return true;
		if (!phone && !id) {
			/* 只有显式选择模拟联调才用示例号。 */
			if (!demo || (!protocol && !setting(s, PLATFORM_IP) && !setting(s, PLATFORM_PORT)))
				return true;
			phone = id = EXAMPLE_ID;
		}
		if (!phone || !id || !bcd_identity(platform->identity, phone, true) ||
		    !bcd_identity(platform->identity + 6, id, false)) {
			log_error("平台", "请同时设置 TERMINAL_PHONE 和 TERMINAL_ID，缺少或无效的项目为 %s",
				  !phone ? "TERMINAL_PHONE" : "TERMINAL_ID");
			return false;
		}
	}
	platform->enabled = true;
	return true;
}

/* 保留最近一次平台状态给 info 查询。旧连接退出时不能覆盖新平台状态。 */
static void record_event(struct terminal *t, struct log_limit *limit, int error,
			 const char *fmt, va_list args)
{
	char message[112];
	bool current;

	vsnprintf(message, sizeof(message), fmt, args);
	if (error == ENETUNREACH)
		snprintf(message, sizeof(message), "无可用路由，输入 net status 检查，4G 用 net start，1 秒后重试");
	pthread_mutex_lock(&t->lock);
	current = t->platform.version == t->link.version && !t->stop;
	if (current) {
		snprintf(t->network_status, sizeof(t->network_status), "%s:%u %s",
			 t->link.ip, t->link.port, message);
		if (error) {
			size_t used = strlen(t->network_status);
			snprintf(t->network_status + used, sizeof(t->network_status) - used, " errno=%d", error);
		}
	}
	pthread_mutex_unlock(&t->lock);
	if (current && (!limit || log_due(limit, error)))
		log_write(error ? "ERROR" : (limit ? "WARN" : "INFO"), "平台", error,
			  "%s:%u %s", t->link.ip, t->link.port, message);
}

void network_event(struct terminal *t, int error, const char *fmt, ...)
{
	va_list args;
	va_start(args, fmt);
	record_event(t, NULL, error, fmt, args);
	va_end(args);
}

void network_failure(struct terminal *t, struct log_limit *limit, int error, const char *fmt, ...)
{
	va_list args;
	va_start(args, fmt);
	record_event(t, limit, error, fmt, args);
	va_end(args);
}

bool send_all(int fd, const void *data, size_t length)
{
	const uint8_t *buf = data;

	while (length) {
		ssize_t n = send(fd, buf, length, MSG_NOSIGNAL);
		if (n < 0 && errno == EINTR)
			continue;
		if (!n)
			errno = EPIPE;
		if (n <= 0)
			return false;
		length -= n;
		buf += n;
	}
	return true;
}

/* 切换平台只让原会话退出，采样、风扇和声光报警继续工作。 */
bool session_ended(struct terminal *t)
{
	bool ended;
	pthread_mutex_lock(&t->lock);
	ended = t->stop || t->platform.version != t->link.version;
	pthread_mutex_unlock(&t->lock);
	return ended;
}

void *platform_worker(void *arg)
{
	struct terminal *t = arg;

	while (!stopping(t)) {
		pthread_mutex_lock(&t->lock);
		t->link = t->platform;
		pthread_mutex_unlock(&t->lock);
		if (!t->link.enabled)
			usleep(100000);
		else if (t->link.v21)
			v21_worker(t);
		else
			lab_worker(t);
	}
	return NULL;
}
