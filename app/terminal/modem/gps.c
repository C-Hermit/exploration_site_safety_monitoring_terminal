#include "modem/gps.h"
#include "core/terminal.h"
#include <hal/modem.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

/* RMC 坐标采用度分格式，纬度两位度、经度三位度，方向由独立字段给出。 */
static const char *coordinate(const char *p, int width, int limit, const char *directions,
			      double *result)
{
	int i, degrees = 0;
	double minutes;
	bool nonzero;
	if (strspn(p, "0123456789") != (size_t)width)
		return NULL;
	for (i = 0; i < width - 2; ++i)
		degrees = degrees * 10 + (p[i] - '0');
	p += i;
	if (degrees > limit || *p >= '6')
		return NULL;
	minutes = strtod(p, NULL);
	nonzero = p[0] != '0' || p[1] != '0';
	p += 2;
	if (*p == '.') {
		++p;
		if (*p < '0' || *p > '9')
			return NULL;
		while (*p >= '0' && *p <= '9') {
			nonzero |= *p != '0';
			p++;
		}
	}
	if ((degrees == limit && nonzero) || *p != ',' || !p[1] ||
	    !strchr(directions, p[1]) || p[2] != ',')
		return NULL;
	*result = (degrees + minutes / 60.0) * (p[1] == directions[0] ? 1 : -1);
	return p + 3;
}

/* 只接受校验正确的 RMC 语句。其他语句与损坏帧不刷新定位有效期。 */
static int parse_rmc(const char *line, struct position *point)
{
	const char *p, *status, *star;
	unsigned char sum = 0;
	if (strncmp(line, "$GPRMC,", 7) && strncmp(line, "$GNRMC,", 7))
		return -1;
	star = strchr(line + 7, '*');
	if (!star || strlen(star + 1) != 2 || strspn(star + 1, "0123456789abcdefABCDEF") != 2)
		return -1;
	for (p = line + 1; p < star; p++)
		sum ^= (unsigned char)*p;
	if (sum != strtoul(star + 1, NULL, 16))
		return -1;
	status = strchr(line + 7, ',');
	if (!status || status + 2 >= star || status[2] != ',')
		return -1;
	if (status[1] == 'V')
		return 0;
	if (status[1] != 'A')
		return -1;
	/* 定位有效时还要检查经纬度及南北、东西方向。 */
	p = coordinate(status + 3, 4, 90, "NS", &point->lat);
	return p && coordinate(p, 5, 180, "EW", &point->lon) ? 1 : -1;
}

int rmc_fix(const char *line)
{
	struct position point;
	return parse_rmc(line, &point);
}

void *gps_worker(void *arg)
{
	struct terminal *t = arg;
	char port[SETTING_SIZE] = "";
	int fd = -1;
	int64_t expires = 0, retry = 0, last_rmc = 0, last_data = 0, last_bad = 0;
	const char *waiting = "串口已打开，等待 RMC";
	struct log_limit failures = {0}, invalid = {0};
	const char *reason = NULL, *previous = NULL;
	char line[128], buf[256];
	size_t used = 0;
	struct position position = {0};
	if (t->demo)
		return NULL;
	while (!stopping(t)) {
		int64_t now = now_ms();
		bool changed, current;
		pthread_mutex_lock(&t->lock);
		changed = strcmp(port, t->settings.value[GPS_DEVICE]) != 0;
		if (changed)
			strcpy(port, t->settings.value[GPS_DEVICE]);
		pthread_mutex_unlock(&t->lock);
		if (changed) {
			if (fd >= 0)
				close(fd);
			fd = -1;
			retry = expires = last_rmc = 0;
			previous = reason = NULL;
			failures = invalid = (struct log_limit){0};
			position = (struct position){0};
		}
		if (!*port) {
			usleep(50000);
			continue;
		}
		if (fd < 0 && now >= retry) {
			fd = modem_open(port);
			retry = now + 2000;
			used = 0;
			if (fd < 0) {
				int error = errno;
				reason = "串口打开或设置失败";
				if (log_due(&failures, error))
					log_fail("GPS", error, "%s %s，2 秒后重试", port, reason);
			} else {
				last_rmc = now;
				last_data = last_bad = 0;
				reason = waiting;
			}
		}
		if (fd >= 0) {
			ssize_t i, n = read(fd, buf, sizeof(buf));
			if (n > 0)
				last_data = now;
			if (!n || (n < 0 && errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR)) {
				int error = n ? errno : EIO;
				reason = n ? "读取串口失败" : "串口已断开";
				if (log_due(&failures, error))
					log_fail("GPS", error, "%s %s，2 秒后重试", port, reason);
				close(fd);
				fd = -1;
				expires = 0;
				retry = now + 2000;
			}
			for (i = 0; i < n; ++i) {
				if (buf[i] == '$')
					used = 0;
				if (buf[i] == '\n' || buf[i] == '\r') {
					int fix;
					struct position point = {0};
					line[used] = '\0';
					fix = parse_rmc(line, &point);
					if (fix == 1)
						position = point;
					if (fix >= 0) {
						last_rmc = now;
						expires = fix ? now + 5000 : 0;
						reason = fix ? "已定位" : "RMC 状态 V，未定位";
						failures = (struct log_limit){0};
					} else if (!strncmp(line, "$GPRMC,", 7) || !strncmp(line, "$GNRMC,", 7)) {
						last_bad = now;
						if (log_due(&invalid, 1))
							log_warn("GPS", "%s RMC 格式或校验和错误，已忽略", port);
					}
					used = 0;
				} else if (used < sizeof(line) - 1) {
					line[used++] = buf[i];
				} else {
					used = 0;
				}
			}
		}
		if (fd >= 0 && now - last_rmc >= 5000) {
			if (!last_data || now - last_data >= 5000)
				reason = "连续 5 秒未收到串口数据，请先输入 gps status";
			else if (last_bad && now - last_bad < 5000)
				reason = "收到 RMC 但格式或校验和错误";
			else
				reason = "串口有数据，连续 5 秒未收到 GPRMC/GNRMC，请检查 RMC 输出";
		}
		pthread_mutex_lock(&t->lock);
		/* 切换端口时丢弃旧串口最后一批数据。 */
		current = !strcmp(port, t->settings.value[GPS_DEVICE]);
		if (current) {
			t->data.gps = now < expires;
			t->data.gps_fault = fd < 0;
			t->data.gps_reason = reason;
			t->data.position.lat = position.lat;
			t->data.position.lon = position.lon;
		}
		pthread_mutex_unlock(&t->lock);
		if (current && fd >= 0 && previous != reason) {
			log_write(now < expires || reason == waiting ? "INFO" : "WARN",
				  "GPS", 0, "%s %s", port, reason);
			previous = reason;
		}
		usleep(50000);
	}
	if (fd >= 0)
		close(fd);
	return NULL;
}
