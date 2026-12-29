#define _GNU_SOURCE
#include "suite.h"
#include "modem/call.h"
#include "modem/data.h"
#include "modem/gps.h"
#include <hal/modem.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

struct response { int master; const char *reply; };

/* answer_at：读取模拟 AT 模块收到的命令并发送预设响应。 */
static void answer_at(int master, const char *expected, const char *reply)
{
	struct pollfd p = { .fd = master, .events = POLLIN };
	char command[64];
	size_t i = 0;
	do {
		assert(i < sizeof(command) - 1);
		assert(poll(&p, 1, 3000) == 1);
		assert(read(master, &command[i], 1) == 1);
	} while (command[i++] != '\r');
	command[i] = '\0';
	assert(!strcmp(command, expected));
	assert(write(master, reply, strlen(reply)) == (ssize_t)strlen(reply));
}

static void *mock_modem(void *arg)
{
	struct response *r = arg;
	answer_at(r->master, "ATD+123456789;\r", r->reply);
	return NULL;
}

static void wait_for_gps_command(struct terminal *t)
{
	int i;
	for (i = 0; i < 200; i++) {
		bool done;
		pthread_mutex_lock(&t->lock);
		done = t->modem.gps_request == GPS_IDLE;
		pthread_mutex_unlock(&t->lock);
		if (done)
			return;
		usleep(10000);
	}
	assert(0 && "GNSS operation did not finish");
}

/* AT 口使用伪串口，GPS 口只用来检查配置，不创建真实设备连接。 */
static void verify_gnss(int master, const char *slave)
{
	struct terminal t = { .lock = PTHREAD_MUTEX_INITIALIZER };
	struct pollfd port = { .fd = master, .events = POLLIN };
	pthread_t thread;
	command(&t, "gps start");
	assert(t.modem.gps_request == GPS_IDLE);
	command(&t, "apply");
	strcpy(t.settings.value[AT_DEVICE], slave);
	strcpy(t.settings.value[GPS_DEVICE], "/dev/mock-nmea");
	t.modem.local_gps = true;
	assert(!pthread_create(&thread, NULL, call_worker, &t));
	command(&t, "gps status");
	answer_at(master, "AT+QGPS?\r", "AT+QGPS?\r\n+QGPS: 0\r\nOK\r\n");
	answer_at(master, "AT+QGPSCFG=\"outport\"\r", "\r\n+QGPSCFG: \"outport\",\"usbnmea\"\r\nOK\r\n");
	answer_at(master, "AT+QGPSCFG=\"gpsnmeatype\"\r", "\r\n+QGPSCFG: \"gpsnmeatype\",31\r\nOK\r\n");
	wait_for_gps_command(&t);
	command(&t, "gps start");
	answer_at(master, "AT+QGPS?\r", "\r\n+QGPS: 0\r\nOK\r\n");
	answer_at(master, "AT+QGPS=1\r", "\r\nOK\r\n");
	wait_for_gps_command(&t);
	assert(!snapshot(&t).gps); /* AT 返回 OK 不代表已定位。 */
	command(&t, "gps start");
	answer_at(master, "AT+QGPS?\r", "\r\n+QGPS: 1\r\nOK\r\n");
	wait_for_gps_command(&t);
	assert(poll(&port, 1, 250) == 0);
	command(&t, "gps start");
	answer_at(master, "AT+QGPS?\r", "\r\n+CME ERROR: 507\r\n");
	wait_for_gps_command(&t);
	assert(poll(&port, 1, 250) == 0);
	pthread_mutex_lock(&t.lock);
	t.stop = true;
	pthread_mutex_unlock(&t.lock);
	pthread_join(thread, NULL);
	pthread_mutex_destroy(&t.lock);
}

/* 在伪串口上跑真正的拨号线程。号码不匹配时不得有字节发出，匹配后只拨一次。 */
static void verify_dial_worker(struct response *r, const char *slave)
{
	struct terminal t = { .lock = PTHREAD_MUTEX_INITIALIZER };
	struct pollfd port = { .fd = r->master, .events = POLLIN };
	pthread_t thread;
	int i;

	command(&t, "set PLATFORM_PROTOCOL v21");
	command(&t, "set PLATFORM_IP 127.0.0.1");
	command(&t, "set ALLOWED_PHONE 999999");
	command(&t, "apply");
	strcpy(t.settings.value[AT_DEVICE], slave);
	t.data.alarm_mask = BIT_OF(LIGHT);
	t.data.incident = 1;
	assert(!pthread_create(&thread, NULL, call_worker, &t));
	assert(poll(&port, 1, 350) == 0);
	assert(snapshot(&t).dial == DIAL_PENDING);
	/* 平台号码在解除后才到达，本轮不得补拨。下一轮仍须核对允许号码。 */
	pthread_mutex_lock(&t.lock);
	t.data.alarm_mask = 0;
	strcpy(t.modem.phone, "999999");
	pthread_mutex_unlock(&t.lock);
	assert(poll(&port, 1, 350) == 0);
	assert(snapshot(&t).dial == DIAL_IDLE);
	pthread_mutex_lock(&t.lock);
	t.data.incident++;
	t.data.alarm_mask = BIT_OF(GAS);
	t.confirmed.dial_sources = BIT_OF(GAS);
	strcpy(t.modem.phone, "+123456789");
	pthread_mutex_unlock(&t.lock);
	assert(poll(&port, 1, 350) == 0);
	assert(snapshot(&t).dial == DIAL_PENDING);
	/* 即使号码匹配，其他来源的应答和未确认状态也不能写出 ATD。 */
	pthread_mutex_lock(&t.lock);
	t.confirmed.dial_sources = BIT_OF(LIGHT);
	/* 只更新测试授权号码，避免 apply 把伪串口还原为板端设备。 */
	strcpy(t.settings.value[ALLOWED_PHONE], "+123456789");
	pthread_mutex_unlock(&t.lock);
	assert(poll(&port, 1, 300) == 0 && snapshot(&t).dial == DIAL_PENDING);
	pthread_mutex_lock(&t.lock);
	t.confirmed.dial_sources = 0;
	pthread_mutex_unlock(&t.lock);
	assert(poll(&port, 1, 250) == 0);
	pthread_mutex_lock(&t.lock);
	t.confirmed.dial_sources = BIT_OF(GAS);
	pthread_mutex_unlock(&t.lock);
	r->reply = "\r\nOK\r\n";
	mock_modem(r);
	for (i = 0; i < 100 && snapshot(&t).dial != DIAL_SUBMITTED; ++i)
		usleep(10000);
	assert(snapshot(&t).dial == DIAL_SUBMITTED);
	assert(poll(&port, 1, 350) == 0);
	pthread_mutex_lock(&t.lock);
	t.stop = true;
	pthread_mutex_unlock(&t.lock);
	pthread_join(thread, NULL);
	pthread_mutex_destroy(&t.lock);
}

static void serial(void)
{
	struct response r = { .master = posix_openpt(O_RDWR | O_NOCTTY) };
	char *slave;
	int i, keep;
	pthread_t thread;
	struct terminal t = { .lock = PTHREAD_MUTEX_INITIALIZER,
		.data = { .gps = -1 } };
	const char valid[] = "$GPRMC,123519,A,4807.038,N,01131.000,E,022.4,084.4,230394,003.1,W*6A";
	const char lost[] = "$GPRMC,123519,V,4807.038,N,01131.000,E,022.4,084.4,230394,003.1,W*7D";
	assert(rmc_fix(valid) == 1);
	assert(rmc_fix(lost) == 0);
	assert(rmc_fix("$GPRMC,123519,A,,,,*FF") == -1);
	assert(rmc_fix("$GNRMC,123519,A,4807.038,N,01131.000,E,022.4,084.4,230394,003.1,W*74") == 1);
	assert(r.master >= 0 && !grantpt(r.master) && !unlockpt(r.master));
	slave = ptsname(r.master);
	assert(slave);
	keep = open(slave, O_RDWR | O_NOCTTY);
	assert(keep >= 0);
	assert(modem_dial(slave, "123;\r") < 0);
	for (i = 0; i < 2; ++i) {
		r.reply = i ? "\r\nERROR\r\n" : "ATD+123456789;\r\r\nOK\r\n";
		assert(!pthread_create(&thread, NULL, mock_modem, &r));
		assert((modem_dial(slave, "+123456789") == 0) == (i == 0));
		pthread_join(thread, NULL);
	}
	verify_gnss(r.master, slave);
	verify_dial_worker(&r, slave);
	strcpy(t.settings.value[GPS_DEVICE], slave);
	t.modem.local_gps = true;
	assert(!pthread_create(&thread, NULL, gps_worker, &t));
	for (i = 0; i < 650; ++i) {
		const char *reason = snapshot(&t).gps_reason;
		if (reason && strstr(reason, "未收到串口数据"))
			break;
		usleep(10000);
	}
	assert(i < 650);
	assert(snapshot(&t).gps == 0);
	assert(dprintf(r.master, "$GPGGA,1234\r\n") > 0);
	usleep(200000);
	assert(strstr(snapshot(&t).gps_reason, "串口有数据"));
	assert(dprintf(r.master, "$GPRMC,123519,A,,,,*FF\r\n") > 0);
	usleep(200000);
	assert(strstr(snapshot(&t).gps_reason, "格式或校验和错误"));
	assert(write(r.master, valid, 10) == 10);
	usleep(100000);
	assert(write(r.master, valid + 10, strlen(valid) - 10) == (ssize_t)strlen(valid) - 10);
	assert(write(r.master, "\r\n", 2) == 2);
	for (i = 0; i < 100 && snapshot(&t).gps != 1; ++i) usleep(10000);
	assert(snapshot(&t).gps == 1);
	assert(snapshot(&t).position.lat > 48.117 && snapshot(&t).position.lat < 48.118);
	assert(snapshot(&t).position.lon > 11.516 && snapshot(&t).position.lon < 11.517);
	assert(write(r.master, lost, strlen(lost)) == (ssize_t)strlen(lost));
	assert(write(r.master, "\r\n", 2) == 2);
	for (i = 0; i < 100 && snapshot(&t).gps != 0; ++i) usleep(10000);
	assert(snapshot(&t).gps == 0);
	pthread_mutex_lock(&t.lock);
	t.stop = true;
	pthread_mutex_unlock(&t.lock);
	pthread_join(thread, NULL);
	pthread_mutex_destroy(&t.lock);
	close(keep);
	close(r.master);
}

void test_modem(void)
{
	assert(valid_apn("cmnet") && valid_apn("test-1.apn"));
	assert(!valid_apn("") && !valid_apn("-i") && !valid_apn("bad apn") && !valid_apn("x;cmd"));
	serial();
}
