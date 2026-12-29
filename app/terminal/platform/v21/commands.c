#include "platform/v21/commands.h"
#include "platform/v21/protocol.h"
#include "core/terminal.h"
#include <stdio.h>
#include <string.h>

/* 表 8 规定 12 字节 ASCII，位数不足时尾部用 0x00 填满。 */
static const char *phone_problem(const uint8_t *body, size_t n)
{
	size_t len = 0, i;
	if (n != PHONE_BODY_SIZE)
		return "号码字段应为 12 字节，11 位手机号末尾需补 0x00";
	while (len < n && body[len] >= '0' && body[len] <= '9')
		len++;
	if (len < 3)
		return "号码为空或不足 3 位 ASCII 数字";
	for (i = len; i < n; ++i)
		if (body[i])
			return "数字后的填充必须全为 0x00";
	return NULL;
}

/* 通用应答前四字节回显流水号和消息 ID，第五字节为执行结果。 */
const char *apply_v21_command(struct terminal *t, uint16_t id, const uint8_t *p,
			      uint16_t n, uint8_t reply[9])
{
	const char *problem = NULL;
	pthread_mutex_lock(&t->lock);
	/* 配置已切换时，旧连接迟到的控制帧不得操作新设备。 */
	if (t->link.version != t->platform.version) {
		reply[4] = 1;
		pthread_mutex_unlock(&t->lock);
		return "会话已切换";
	}
	switch (id) {
	case ALARM_COMMAND:
		/* 箱门报警是独立来源；解除时不得抹掉仍然越限的本地报警。 */
		if (n != 1 || *p > 1)
			reply[4] = 2;
		else {
			t->control.remote_alarm = *p != 0;
			reply[4] = 0; /* 官方通用应答 0 表示成功。 */
		}
		break;
	case ACCESS_COMMAND:
		if (n != 1 || *p > 1)
			reply[4] = 2;
		else {
			t->control.access_granted = *p != 0;
			reply[4] = 0;
		}
		break;
	case PHONE_COMMAND:
		problem = phone_problem(p, n);
		if (problem) {
			reply[4] = 2;
			snprintf(t->modem.phone_error, sizeof(t->modem.phone_error), "0x8813 体长=%u，%s", n, problem);
		} else {
			memcpy(t->modem.phone, p, PHONE_BODY_SIZE);
			t->modem.phone[PHONE_BODY_SIZE] = '\0';
			t->modem.phone_error[0] = '\0';
		}
		break;
	case FAN_COMMAND:
		if (n != 1 || *p > 1) {
			reply[4] = 2;
		} else if (!t->control.fan_available) {
			reply[4] = 1;
			problem = "风扇不可用";
		} else {
			t->control.fan_test_until = 0;
			t->control.fan_on = *p == 1;
			t->control.fan_off = !*p && (t->data.alarm_mask & FAN_ALARMS);
		}
		break;
	case WORK_COMMAND:
		if (n != 1 || *p > 2)
			reply[4] = 2;
		else
			t->control.remote_work = *p;
		break;
	case TEMP_COMMAND:
		/* 温度命令使用专用应答，后四字节回传当前上下限。 */
		if (n != 4 || (int16_t)word(p) <= (int16_t)word(p + 2)) {
			reply[4] = 1;
		} else {
			/* 协议单位为 0.01 ℃，采样端用毫摄氏度。 */
			t->control.temp_limits = true;
			t->control.temp_max_mc = (int16_t)word(p) * 10;
			t->control.temp_min_mc = (int16_t)word(p + 2) * 10;
		}
		put_word(reply + 5, t->control.temp_max_mc / 10);
		put_word(reply + 7, t->control.temp_min_mc / 10);
		break;
	default:
		reply[4] = 3; /* 不支持该指令 */
		problem = "不支持的指令";
	}
	pthread_mutex_unlock(&t->lock);
	return problem;
}
