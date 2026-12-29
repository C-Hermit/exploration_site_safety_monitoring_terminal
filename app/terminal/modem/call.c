#include "modem/call.h"
#include "modem/gps.h"
#include "core/terminal.h"
#include <hal/modem.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

/* request_gps：向 AT 工作线程提交 GPS 控制请求。 */
void request_gps(struct terminal *t, const char *action)
{
	const char *error = NULL;
	pthread_mutex_lock(&t->lock);
	if (t->demo)
		error = "模拟模式不向模块发送 AT 指令";
	else if (!t->modem.local_gps)
		error = "固定 GPS 设备尚未启用";
	else if (t->modem.gps_request != GPS_IDLE)
		error = "上一条 GPS 操作尚未结束";
	else
		t->modem.gps_request = !strcmp(action, "start") ? GPS_START : GPS_STATUS;
	pthread_mutex_unlock(&t->lock);
	if (error)
		log_warn("GPS", "%s", error);
	else
		log_info("GPS", "已提交 gps %s，等待模块响应", action);
}

/* 与拨号共用 AT 口。每次只做一步，在下一条指令发送前重新检查拨号请求。 */
static enum gps_request gps_step(const char *port, enum gps_request request)
{
	char answer[128];
	enum gnss_op op;
	int mask;
	const char *name;

	switch (request) {
	case GPS_START:
	case GPS_STATUS: op = GNSS_STATE; name = "AT+QGPS?"; break;
	case GPS_ENABLE: op = GNSS_ON; name = "AT+QGPS=1"; break;
	case GPS_OUTPUT: op = GNSS_OUTPUT; name = "QGPSCFG outport"; break;
	case GPS_NMEA: op = GNSS_NMEA; name = "QGPSCFG gpsnmeatype"; break;
	default: return GPS_IDLE;
	}
	if (modem_gnss(port, op, answer, sizeof(answer)) < 0) {
		log_fail("GPS", errno, "%s %s 失败，%s", port, name, answer);
		return GPS_IDLE;
	}
	if (op == GNSS_STATE) {
		if ((answer[0] != '0' && answer[0] != '1') ||
		    (answer[1] && answer[1] != ',')) {
			log_error("GPS", "%s 返回未知的 +QGPS 状态，已停止操作", port);
			return GPS_IDLE;
		}
		bool on = answer[0] == '1';
		log_info("GPS", "%s GNSS 引擎%s", port, on ? "已开启" : "已关闭");
		if (request == GPS_START)
			return on ? GPS_IDLE : GPS_ENABLE;
		if (!on)
			log_info("GPS", "查询结束后可输入 gps start 开启定位");
		return GPS_OUTPUT;
	}
	if (op == GNSS_ON) {
		log_info("GPS", "模块已接受 GNSS 启动请求，定位状态请查看 info");
	} else if (op == GNSS_OUTPUT) {
		if (strstr(answer, "\"usbnmea\""))
			log_info("GPS", "NMEA 输出端口为 usbnmea");
		else
			log_warn("GPS", "未确认 USB NMEA 输出，请检查 AT+QGPSCFG=\"outport\"");
		return GPS_NMEA;
	} else if (sscanf(answer, "\"gpsnmeatype\" , %d", &mask) == 1 && mask >= 0 && mask <= 31) {
		log_write(mask & 2 ? "INFO" : "WARN", "GPS", 0, "gpsnmeatype=%d，%s RMC 输出",
			  mask, mask & 2 ? "已启用" : "未启用");
	} else {
		log_warn("GPS", "无法识别 gpsnmeatype 查询结果");
	}
	return GPS_IDLE;
}

/* 调用方持锁，检查本轮动作所依赖的事件、平台确认与号码。 */
static const char *dial_blocker(const struct terminal *t)
{
	const char *allowed = setting(&t->settings, ALLOWED_PHONE);
	if (t->platform.enabled && t->platform.v21 &&
	    !(t->confirmed.dial_sources & t->data.alarm_mask & DIAL_ALARMS))
		return "等待本次报警 0x0200 的平台确认";
	if (!t->modem.phone[0])
		return "等待平台下发报警号码";
	if (!t->demo && !allowed)
		return "未配置 ALLOWED_PHONE";
	if (allowed && strcmp(allowed, t->modem.phone))
		return "平台号码与 ALLOWED_PHONE 不一致，未拨打";
	return NULL;
}

void *call_worker(void *arg)
{
	struct terminal *t = arg;
	char port[SETTING_SIZE];
	unsigned int handled = 0, waiting = 0;
	const char *previous = NULL;
	while (!stopping(t)) {
		char phone[sizeof(t->modem.phone)];
		const char *reason = NULL;
		unsigned int incident, version;
		enum gps_request request;
		bool dial = false;
		pthread_mutex_lock(&t->lock);
		request = t->modem.gps_request;
		version = t->platform.version;
		incident = (t->data.alarm_mask & DIAL_ALARMS) ? t->data.incident : 0;
		strcpy(port, t->settings.value[AT_DEVICE]);
		if (!incident) {
			t->data.dial = DIAL_IDLE;
		} else if (incident != handled) {
			t->data.dial = DIAL_PENDING;
			reason = dial_blocker(t);
			if (!reason && !t->stop) {
				strcpy(phone, t->modem.phone);
				dial = true;
			}
		}
		pthread_mutex_unlock(&t->lock);
		/* 报警解除后不追拨。记录最后一个未满足的条件，避免空闲状态掩盖漏拨。 */
		if (previous && waiting != incident)
			log_warn("拨号", "事件 #%u 环境报警已结束，未发出 ATD（%s）",
				 waiting, previous);
		if (reason && (waiting != incident || previous != reason))
			log_warn("拨号", "事件 #%u %s", incident, reason);
		waiting = incident;
		previous = reason;
		if (dial) {
			enum dial_state result;
			const char *detail = NULL;
			/* 日志输出时报警可能刚好解除。提交前重新核对，串口 I/O 不持锁。 */
			pthread_mutex_lock(&t->lock);
			if (t->stop || t->platform.version != version || t->data.incident != incident ||
			    !(t->data.alarm_mask & DIAL_ALARMS) || dial_blocker(t) ||
			    strcmp(t->modem.phone, phone) || strcmp(t->settings.value[AT_DEVICE], port)) {
				pthread_mutex_unlock(&t->lock);
				continue;
			}
			handled = incident; /* 同一事件即使拨号失败也不反复拨打。 */
			pthread_mutex_unlock(&t->lock);
			if (t->demo) {
				result = DIAL_SIMULATED;
				log_info("拨号", "事件 #%u 模拟拨号，未发送 AT 指令", incident);
			} else if (modem_dial_status(port, phone, &detail) < 0) {
				result = DIAL_FAILED;
				log_fail("拨号", errno, "事件 #%u %s ATD 失败，%s", incident, port, detail);
			} else {
				result = DIAL_SUBMITTED;
				log_info("拨号", "事件 #%u %s 模块已接受拨号指令，未确认接通", incident, port);
			}
			pthread_mutex_lock(&t->lock);
			if (t->data.incident == incident && (t->data.alarm_mask & DIAL_ALARMS))
				t->data.dial = result;
			pthread_mutex_unlock(&t->lock);
		} else if (!t->demo && request != GPS_IDLE) {
			enum gps_request next = gps_step(port, request);
			pthread_mutex_lock(&t->lock);
			t->modem.gps_request = next;
			pthread_mutex_unlock(&t->lock);
		}
		usleep(100000);
	}
	return NULL;
}
