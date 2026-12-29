/* 报警规则只依赖前后两轮读数和状态，不操作硬件、网络或线程锁。 */
#include "monitor/alarm.h"

/* 解除边界限制在 ADC 量程内，报警判定和串口说明共用同一计算。 */
int alcohol_clear_mv(const struct input_status *status)
{
	if (status->low != INT_MIN) {
		int limit = status->low + ALCOHOL_HYST_MV;
		return limit > 1800 ? 1800 : limit;
	}
	return status->high < ALCOHOL_HYST_MV ? 0 : status->high - ALCOHOL_HYST_MV;
}

/* 仅在酒精报警已经触发、当前原值已回到触发线安全侧时调用。 */
static bool alcohol_recovered(int *count, const struct input_status *status, int mv)
{
	int clear = alcohol_clear_mv(status);
	bool safe = status->low != INT_MIN ? mv >= clear : mv <= clear;

	if (!safe) {
		*count = 0;
		return false;
	}
	if (++(*count) < ALCOHOL_CLEAR_SAMPLES)
		return false;
	*count = 0;
	return true;
}

/* ADC 报警看原值，显示才用滤波值。已启用通道缺测时不解除原报警。 */
void evaluate_alarms(struct snapshot *s, int *alcohol_clear_count)
{
	int i;
	s->alarm_mask &= s->enabled & (BIT_OF(SENSOR_COUNT) - 1);
	s->fault = false;
	for (i = 0; i < SENSOR_COUNT; ++i) {
		const struct input_status *status = &s->input[i];
		int v;
		if (!(s->enabled & BIT_OF(i)))
			continue;
		v = i < ADC_COUNT ? s->raw_mv[i] : s->reading[i];
		if (v == NO_READING || !status->configured) {
			if (i == ALCOHOL)
				*alcohol_clear_count = 0;
			s->fault = true;
			continue; /* 缺测时保留该通道上次的报警位，直到获得有效读数。 */
		}
		if (v <= status->low || v >= status->high) {
			if (i == ALCOHOL)
				*alcohol_clear_count = 0;
			s->alarm_mask |= BIT_OF(i);
		} else if (i != ALCOHOL || !(s->alarm_mask & BIT_OF(i)) ||
			   alcohol_recovered(alcohol_clear_count, status, v)) {
			s->alarm_mask &= ~BIT_OF(i);
		}
	}
	/* 作业状态每轮重新计算，解除后不保留旧位，也不参与拨号或风扇联动。 */
	if (s->work_status)
		s->alarm_mask |= REMOTE_WORK;
}

/* 平台关闭风扇只抑制已有报警源，新的危险源触发后恢复自动联动。 */
static bool new_hazard(unsigned int previous, unsigned int current)
{
	return (current & ~previous & FAN_ALARMS) != 0;
}

bool fan_required(unsigned int previous, unsigned int current, bool suppressed)
{
	return (current & FAN_ALARMS) && (!suppressed || new_hazard(previous, current));
}

bool starts_incident(unsigned int previous, unsigned int current, bool suppressed)
{
	/* 即使温度报警还在，环境报警解除后再次触发也属于新的拨号事件。 */
	return (current && !previous) ||
	       ((current & DIAL_ALARMS) && !(previous & DIAL_ALARMS)) ||
	       (new_hazard(previous, current) && (suppressed || !(previous & FAN_ALARMS)));
}
