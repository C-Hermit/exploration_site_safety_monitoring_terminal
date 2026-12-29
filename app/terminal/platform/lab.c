/* 仅供 tools/platform.js 文本联调。课题服务器使用 v21/session.c。 */
#include "platform/lab.h"
#include "platform/network.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

/* send_line：向文本联调平台发送一行协议文本。 */
static bool send_line(int fd, const char *line)
{
	return send_all(fd, line, strlen(line));
}

/* reply：读取并规范化文本联调平台响应。 */
static bool reply(int fd, char *buf, size_t size)
{
	int64_t deadline = now_ms() + 2000;
	size_t i;
	for (i = 0; i < size - 1 && now_ms() < deadline; ++i) {
		ssize_t received = recv(fd, buf + i, 1, 0);
		if (received <= 0 || !buf[i]) {
			if (received >= 0)
				errno = received ? EPROTO : ECONNRESET;
			return false;
		}
		if (buf[i] == '\n') {
			buf[i] = '\0';
			return true;
		}
	}
	errno = i == size - 1 ? EMSGSIZE : ETIMEDOUT;
	return false;
}

static bool valid_number(const char *number)
{
	const char *digits = number + (number[0] == '+');
	size_t n = strlen(digits);
	return n >= 3 && n <= 15 && strspn(digits, "0123456789") == n;
}

static bool parse_reply(char *line, int *gps, char **phone, unsigned int *fan_off)
{
	char *save, *ok, *fix, *event;
	const char *sep = " \t\r";
	unsigned long n;
	ok = strtok_r(line, sep, &save);
	fix = strtok_r(NULL, sep, &save);
	*phone = strtok_r(NULL, sep, &save);
	event = strtok_r(NULL, sep, &save);
	if (!event || strtok_r(NULL, sep, &save) || strcmp(ok, "OK") ||
	    (strcmp(fix, "-1") && strcmp(fix, "0") && strcmp(fix, "1")) ||
	    (strcmp(*phone, "-") && !valid_number(*phone)) ||
	    strspn(event, "0123456789") != strlen(event))
		return false;
	errno = 0;
	n = strtoul(event, NULL, 10);
	if (errno || n > UINT_MAX)
		return false;
	*gps = atoi(fix);
	*fan_off = (unsigned int)n;
	return true;
}

static int wire_value(const struct snapshot *s, int i)
{
	if (!(s->enabled & BIT_OF(i)) || s->reading[i] == NO_READING)
		return -1;
	/* 联调上报保留报警所依据的本轮原值。 */
	return i < ADC_COUNT ? s->raw_mv[i] : s->reading[i];
}

static bool report(struct terminal *t, const struct snapshot *s)
{
	char line[192], *phone;
	const char *addr = t->link.ip;
	int gps, len, fd = connect_server(&t->link);
	unsigned int fan_off;
	bool ok;
	if (fd < 0)
		return false;
	len = snprintf(line, sizeof(line), "STATUS %u %u %d %d %d %d %d",
		       s->incident, s->alarm_mask, wire_value(s, LIGHT), wire_value(s, ALCOHOL),
		       wire_value(s, GAS), report_beep(s), s->fan);
	if (s->enabled & ~ADC_MASK) {
		unsigned int valid = s->enabled;
		int i;
		for (i = 0; i < SENSOR_COUNT; ++i)
			if (s->reading[i] == NO_READING)
				valid &= ~BIT_OF(i);
		snprintf(line + len, sizeof(line) - len, " %u %u %d %d %d %d",
			 s->enabled, valid, wire_value(s, METHANE), wire_value(s, SULFIDE),
			 wire_value(s, TEMPERATURE), wire_value(s, WORK_TIME));
	}
	strcat(line, "\n");
	ok = send_line(fd, line) && reply(fd, line, sizeof(line));
	if (!ok) {
		int error = errno;
		close(fd);
		errno = error;
		return false;
	}
	close(fd);
	if (!parse_reply(line, &gps, &phone, &fan_off)) {
		errno = EPROTO;
		return false;
	}
	pthread_mutex_lock(&t->lock);
	if (t->link.version != t->platform.version) {
		pthread_mutex_unlock(&t->lock);
		return false;
	}
	if (!t->modem.local_gps)
		t->data.gps = gps;
	/* 实物模式仅允许本机网关控制。迟到的关闭指令必须仍匹配当前事件和报警源。 */
	if (t->demo || !strcmp(addr, "127.0.0.1")) {
		if (strcmp(phone, "-"))
			strcpy(t->modem.phone, phone);
		if (fan_off && s->alarm_mask && fan_off == s->incident && fan_off == t->data.incident &&
		    t->data.alarm_mask == s->alarm_mask)
			t->control.fan_off = true;
	}
	pthread_mutex_unlock(&t->lock);
	return true;
}

void *lab_worker(void *arg)
{
	struct terminal *t = arg;
	int64_t next = 0, retry = 0;
	struct log_limit failures = {0};

	while (!session_ended(t)) {
		struct snapshot s;
		unsigned int dropped;
		bool queued;
		pthread_mutex_lock(&t->lock);
		if (t->link.version != t->platform.version) {
			pthread_mutex_unlock(&t->lock);
			break;
		}
		queued = peek_report(&t->reports, &s, &dropped);
		if (!queued)
			s = t->data;
		pthread_mutex_unlock(&t->lock);
		if (s.ready && now_ms() >= retry && (queued || now_ms() >= next)) {
			bool online = report(t, &s);
			int error = errno;
			bool was_online;
			pthread_mutex_lock(&t->lock);
			if (t->link.version != t->platform.version) {
				pthread_mutex_unlock(&t->lock);
				break;
			}
			was_online = t->data.online;
			t->data.online = online;
			if (!online && !t->modem.local_gps)
				t->data.gps = -1;
			if (online && queued)
				acknowledge_report(&t->reports, dropped);
			pthread_mutex_unlock(&t->lock);
			if (online && !was_online) {
				network_event(t, 0, "lab 已收到平台应答，连接在线");
				failures = (struct log_limit){0};
			} else if (!online && log_due(&failures, error)) {
				network_event(t, error, "lab 状态上报失败，1 秒后重试");
			}
			next = now_ms() + 1000;
			retry = online ? 0 : next;
		}
		usleep(50000);
	}
	return NULL;
}

int lab_begin_path(const struct terminal *t)
{
	int fd = connect_server(&t->platform);
	if (fd >= 0 && !send_line(fd, "PATH\n")) {
		int error = errno;
		close(fd);
		errno = error;
		return -1;
	}
	return fd;
}

bool lab_send_point(int fd, const struct position *point)
{
	char line[128];
	snprintf(line, sizeof(line), "POINT %.7f %.7f\n", point->lon, point->lat);
	return send_line(fd, line);
}

bool lab_end_path(int fd, unsigned int count)
{
	char message[64], response[64];
	snprintf(message, sizeof(message), "END %u\n", count);
	if (!send_line(fd, message) || !reply(fd, response, sizeof(response)))
		return false;
	snprintf(message, sizeof(message), "OK %u", count);
	if (strcmp(response, message)) {
		errno = EPROTO;
		return false;
	}
	return true;
}
