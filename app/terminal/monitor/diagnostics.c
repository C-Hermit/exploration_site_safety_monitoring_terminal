/* 记录本次采样的故障与报警边沿。持续异常只在原因改变时再次输出。 */
#include "monitor/inputs.h"
#include "monitor/alarm.h"
#include <stdio.h>
#include <string.h>

/* sensor_name：返回传感器的显示名称。 */
const char *sensor_name(int i)
{
	static const char *const names[SENSOR_COUNT] = {
		[LIGHT] = "光强", [ALCOHOL] = "酒精", [GAS] = "气体/烟雾",
		[METHANE] = "甲烷探测器", [SULFIDE] = "硫化氢探测器",
		[TEMPERATURE] = "样品箱温度", [WORK_TIME] = "作业时长"
	};
	return names[i];
}

/* mV 阈值规则和报警日志使用同一单位。 */
static void describe_rule(const struct snapshot *s, int i, char *dest, size_t size)
{
	const struct input_status *status = &s->input[i];
	if (!status->configured)
		snprintf(dest, size, "%s 未配置，未作阈值判断", input_setting(i));
	else if (i < ADC_COUNT) {
		bool high = status->high != INT_MAX;
		int trip = high ? status->high : status->low;
		const char *op = high ? ">=" : "<=";
		if (i != ALCOHOL)
			snprintf(dest, size, "%s %d mV", op, trip);
		else if (trip == alcohol_clear_mv(status))
			snprintf(dest, size, "%s %d mV，量程内始终触发，请检查阈值", op, trip);
		else
			snprintf(dest, size, "%s %d mV，连续 %d 次 %s %d mV 解除",
				 op, trip, ALCOHOL_CLEAR_SAMPLES, high ? "<=" : ">=", alcohol_clear_mv(status));
	} else if (i == TEMPERATURE)
		snprintf(dest, size, "允许范围 %d~%d m°C", status->low + 1, status->high - 1);
	else if (i == WORK_TIME)
		snprintf(dest, size, ">= %d s", status->high);
	else
		snprintf(dest, size, "触点为 1");
}

static void log_alarm_change(const struct snapshot *s, int i, const char *rule)
{
	bool active = s->alarm_mask & BIT_OF(i);
	const char *level = active ? "ALARM" : "INFO";
	const char *action = active ? "触发" : "解除";

	if (!(s->enabled & BIT_OF(i))) {
		log_warn("报警", "事件 #%u %s 已停用，清除该报警位", s->incident, sensor_name(i));
	} else if (i < ADC_COUNT) {
		log_write(level, "报警", 0, "事件 #%u %s%s，原值 %d mV，条件 %s，显示 %d mV",
			  s->incident, sensor_name(i), action, s->raw_mv[i], rule, s->reading[i]);
	} else {
		const char *unit = i == TEMPERATURE ? " m°C" : i == WORK_TIME ? " s" : "";
		log_write(level, "报警", 0, "事件 #%u %s%s，读数 %d%s，%s",
			  s->incident, sensor_name(i), action, s->reading[i], unit, rule);
	}
}

void report_inputs(const struct inputs *in, const struct snapshot *old,
		   const struct snapshot *s, bool demo)
{
	int i;
	for (i = 0; i < SENSOR_COUNT; ++i) {
		const struct input_status *prev = &old->input[i], *cur = &s->input[i];
		bool first = !old->ready || !(old->enabled & BIT_OF(i));
		bool changed = (old->alarm_mask ^ s->alarm_mask) & BIT_OF(i);
		char origin[SETTING_SIZE], rule[112];

		if (!(s->enabled & BIT_OF(i)) && !changed)
			continue;
		describe_rule(s, i, rule, sizeof(rule));
		input_origin(in, i, demo, origin, sizeof(origin));
		if ((s->enabled & BIT_OF(i)) && (first || cur->configured != prev->configured ||
		    cur->low != prev->low || cur->high != prev->high)) {
			log_write(cur->configured ? "INFO" : "WARN", "采集", 0,
				  "%s [%s] %s%s", sensor_name(i), origin,
				  cur->configured ? "报警条件 " : "", rule);
		}
		if (cur->problem && (first || cur->problem != prev->problem || cur->error != prev->error)) {
			log_fail("采集", cur->error, "%s [%s] %s%s", sensor_name(i), origin,
				 cur->problem, (s->alarm_mask & BIT_OF(i)) ? "，保留已有报警" : "");
		} else if (!cur->problem && prev->problem && (s->enabled & BIT_OF(i))) {
			log_info("采集", "%s [%s] 读数恢复", sensor_name(i), origin);
		}
		if (changed)
			log_alarm_change(s, i, rule);
	}
	if (s->work_status != old->work_status)
		log_write(s->work_status ? "ALARM" : "INFO", "作业", 0, "事件 #%u 平台作业状态 %d（%s）",
			  s->incident, s->work_status, s->work_status == 1 ? "疲劳驾驶" :
			  s->work_status == 2 ? "野外超时" : "已解除");
}

/* info 可随时重看当前异常。0 mV 是有效采样，不能据此推断传感器已经损坏。 */
void print_input_status(const struct snapshot *s)
{
	int i;
	if (!s->ready) {
		puts("采集线程尚未发布首轮读数");
		return;
	}
	for (i = 0; i < SENSOR_COUNT; i++) {
		const struct input_status *status = &s->input[i];
		char rule[112];

		if (!(s->enabled & BIT_OF(i)))
			continue;
		if (status->problem)
			log_fail("采集", status->error, "%s %s%s", sensor_name(i), status->problem,
				 s->alarm_mask & BIT_OF(i) ? "，保留已有报警" : "");
		if (i == ALCOHOL || !status->configured || (s->alarm_mask & BIT_OF(i))) {
			describe_rule(s, i, rule, sizeof(rule));
			printf("  %s %s%s\n", sensor_name(i), status->configured ? "报警条件 " : "", rule);
		}
	}
	if (s->raw_mv[GAS] == 0 && s->reading[GAS] == 0)
		puts("  气体通道读到 0 mV，若持续为零请检查供电、AD4 接线及采集源");
	if (s->beep < 0)
		puts("  蜂鸣器不可用，请检查 /dev/beep 和设备错误日志");
	if (s->fan < 0)
		puts("  风扇不可用，请检查固定电机设备和驱动错误日志");
	if (s->led < 0)
		puts("  指示灯不可用，请检查 /sys/class/leds 或 /dev/led");
}

/* 观察正在用于联动的同一批样本，不能在控制台再次选择通道或读取设备。 */
static const char *mv_text(char *out, int mv)
{
	if (mv == NO_READING)
		return "--";
	snprintf(out, 12, "%d", mv);
	return out;
}

void observe_adc(const struct inputs *in, const struct snapshot *s, bool demo, unsigned int left)
{
	char origin[SETTING_SIZE], value[5][12];

	if (left == 50) {
		input_origin(in, ALCOHOL, demo, origin, sizeof(origin));
		log_info("采集", "diagnostic adc 酒精来源 [%s]，单位 mV，-- 表示无读数或不适用", origin);
		if (in->path[ALCOHOL])
			log_warn("采集", "ALCOHOL_INPUT 已覆盖板载酒精通道");
	}
	log_info("采集", "ADC %02u 光强=%s 酒精首读=%s 酒精原值=%s 酒精显示=%s 气体=%s 酒精报警=%u",
		 51 - left, mv_text(value[0], s->raw_mv[LIGHT]),
		 mv_text(value[1], in->alcohol_first_mv), mv_text(value[2], s->raw_mv[ALCOHOL]),
		 mv_text(value[3], s->reading[ALCOHOL]), mv_text(value[4], s->raw_mv[GAS]),
		 (unsigned int)!!(s->alarm_mask & BIT_OF(ALCOHOL)));
}
