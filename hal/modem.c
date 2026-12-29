#include <hal/modem.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <string.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

/* modem_open：打开并初始化 AT 串口。 */
int modem_open(const char *port)
{
	struct termios attr;
	int error, fd = open(port, O_RDWR | O_NOCTTY | O_NONBLOCK);
	if (fd < 0)
		return -1;
	if (tcgetattr(fd, &attr) < 0)
		goto fail;
	cfmakeraw(&attr);
	attr.c_cflag |= CLOCAL | CREAD;
	attr.c_cflag &= ~(CRTSCTS | CSTOPB);
	if (cfsetispeed(&attr, B115200) || cfsetospeed(&attr, B115200) ||
	    tcsetattr(fd, TCSANOW, &attr))
		goto fail;
	return fd;
fail:
	error = errno;
	close(fd);
	errno = error;
	return -1;
}

/* 只记录指定前缀的响应，忽略命令回显和无关通知。避免在日志里泄漏拨号号码。 */
static int at_response(int fd, const char **detail, const char *prefix,
		       char *answer, size_t size)
{
	static const char *const responses[] = {"BUSY", "NO CARRIER", "NO ANSWER", "ERROR"};
	size_t i;
	struct pollfd p = { .fd = fd, .events = POLLIN };
	struct timespec start, now;
	char line[128], byte;
	size_t used = 0;
	*detail = "读取 AT 应答失败";
	clock_gettime(CLOCK_MONOTONIC, &start);
	for (;;) {
		int left, ret;
		clock_gettime(CLOCK_MONOTONIC, &now);
		left = 2000 - (now.tv_sec - start.tv_sec) * 1000 -
			(now.tv_nsec - start.tv_nsec) / 1000000;
		if (left <= 0 || (ret = poll(&p, 1, left)) == 0) {
			*detail = "等待 AT 应答超过 2 秒";
			errno = ETIMEDOUT;
			return -1;
		}
		if (ret < 0)
			return -1;
		ret = read(fd, &byte, 1);
		if (ret < 0)
			return -1;
		if (!ret)
			break;
		if (byte != '\n' && byte != '\r') {
			if (!byte || used == sizeof(line) - 1)
				break;
			line[used++] = byte;
			continue;
		}
		line[used] = '\0';
		used = 0;
		if (!strcmp(line, "OK")) {
			if (prefix && !*answer) {
				*detail = "缺少预期的 AT 响应字段";
				errno = EPROTO;
				return -1;
			}
			return 0;
		}
		if (prefix && !strncmp(line, prefix, strlen(prefix))) {
			const char *value = line + strlen(prefix);
			value += strspn(value, " \t");
			if (strlen(value) >= size) {
				*detail = "AT 响应字段过长";
				errno = EOVERFLOW;
				return -1;
			}
			strcpy(answer, value);
		}
		for (i = 0; i < sizeof(responses) / sizeof(responses[0]); ++i) {
			if (!strcmp(line, responses[i])) {
				*detail = responses[i];
				errno = EIO;
				return -1;
			}
		}
		if (answer && !strncmp(line, "+CME ERROR:", 11)) {
			const char *code = line + 11;
			code += strspn(code, " ");
			if (*code && strspn(code, "0123456789") == strlen(code) && strlen(code) <= 5) {
				snprintf(answer, size, "+CME ERROR: %s", code);
				*detail = answer;
				break;
			}
		}
		if (strstr(line, "ERROR")) {
			*detail = "模块返回 ERROR";
			break;
		}
	}
	errno = EIO;
	return -1;
}

static int at_exchange(const char *port, const char *command, const char *prefix,
		       char *answer, size_t size, const char **detail)
{
	size_t len = strlen(command);
	int fd, error, ret = -1;
	*detail = "打开或设置 AT 串口失败";
	fd = modem_open(port);
	if (fd < 0)
		return -1;
	*detail = "清空串口输入失败";
	if (tcflush(fd, TCIFLUSH) == 0) {
		ssize_t sent = write(fd, command, len);
		*detail = "写入 AT 指令失败";
		if (sent == (ssize_t)len)
			ret = at_response(fd, detail, prefix, answer, size);
		else if (sent >= 0)
			errno = EIO;
	}
	error = errno;
	close(fd);
	errno = error;
	if (!ret)
		*detail = "OK";
	return ret;
}

int modem_dial_status(const char *port, const char *phone, const char **detail)
{
	char command[32];
	const char *digits = phone + (phone[0] == '+');
	size_t n = strlen(digits);
	if (n < 3 || n > 15 || strspn(digits, "0123456789") != n) {
		*detail = "号码格式错误";
		errno = EINVAL;
		return -1;
	}
	snprintf(command, sizeof(command), "ATD%s;\r", phone);
	return at_exchange(port, command, NULL, NULL, 0, detail);
}

int modem_gnss(const char *port, enum gnss_op op, char *answer, size_t size)
{
	static const struct { const char *command, *prefix; } ops[] = {
		[GNSS_STATE]  = {"AT+QGPS?\r", "+QGPS:"},
		[GNSS_ON]     = {"AT+QGPS=1\r", NULL},
		[GNSS_OUTPUT] = {"AT+QGPSCFG=\"outport\"\r", "+QGPSCFG:"},
		[GNSS_NMEA]   = {"AT+QGPSCFG=\"gpsnmeatype\"\r", "+QGPSCFG:"}
	};
	const char *detail;
	if (!answer || !size || (unsigned int)op >= sizeof(ops) / sizeof(ops[0])) {
		errno = EINVAL;
		return -1;
	}
	*answer = '\0';
	if (at_exchange(port, ops[op].command, ops[op].prefix, answer, size, &detail) < 0) {
		int error = errno;
		if (detail != answer)
			snprintf(answer, size, "%s", detail);
		errno = error;
		return -1;
	}
	return 0;
}

int modem_dial(const char *port, const char *phone)
{
	const char *detail;
	return modem_dial_status(port, phone, &detail);
}
