/* 监测线程：读取配置 → 采样并判断报警 → 执行联动 → 发布快照。 */
#include "monitor/monitor.h"
#include "monitor/alarm.h"
#include "monitor/inputs.h"
#include "monitor/outputs.h"
#include "core/terminal.h"
#include "monitor/vehicle.h"
#include <errno.h>
#include <string.h>
#include <unistd.h>

/* init_limits：将本地温度阈值初始化到共享控制状态。 */
static void init_limits(struct terminal *t, const struct inputs *inputs)
{
	/* 仅在尚未收到平台温度设置时采用本地允许区间。 */
	if (inputs->configured & BIT_OF(TEMPERATURE)) {
		pthread_mutex_lock(&t->lock);
		if (!t->control.temp_limits) {
			t->control.temp_min_mc = inputs->low[TEMPERATURE] + 1;
			t->control.temp_max_mc = inputs->high[TEMPERATURE] - 1;
		}
		pthread_mutex_unlock(&t->lock);
	}
}

static bool prepare_outputs(struct terminal *t, struct snapshot *s, unsigned int previous)
{
	bool run;
	unsigned int alarms = s->alarm_mask;
	pthread_mutex_lock(&t->lock);
	if (alarm_active(s) || now_ms() >= t->control.beep_test_until)
		t->control.beep_test_until = 0;
	s->beep_testing = t->control.beep_test_until != 0;
	if (alarms || now_ms() >= t->control.fan_test_until)
		t->control.fan_test_until = 0;
	run = t->control.fan_on || t->control.fan_test_until ||
	      fan_required(previous, alarms, t->control.fan_off);
	pthread_mutex_unlock(&t->lock);
	return run;
}

/* 采样和输出动作完成后一次发布。仅覆盖本线程负责的字段，保留 GPS、灯效和网络状态。 */
static void publish_sample(struct terminal *t, struct snapshot *s, const struct inputs *in,
			   const struct snapshot *old)
{
	struct snapshot *data = &t->data;
	unsigned int previous = old->alarm_mask, dropped;
	bool new_event, changed;
	unsigned int watch;

	pthread_mutex_lock(&t->lock);
	changed = previous != s->alarm_mask ||
		  (t->platform.v21 && (data->fan != s->fan || report_beep(data) != report_beep(s) ||
				       data->work_status != s->work_status ||
				       data->vehicle.acc != s->vehicle.acc ||
				       data->vehicle.relay != s->vehicle.relay ||
				       data->vehicle.valid != s->vehicle.valid ||
				       data->remote_alarm != s->remote_alarm ||
				       data->access_granted != s->access_granted));
	new_event = starts_incident(previous, s->alarm_mask, t->control.fan_off);
	if (new_event) {
		data->incident++;
		t->control.fan_off = false;
	}
	if (new_event || !(s->alarm_mask & DIAL_ALARMS)) {
		t->confirmed.dial_sources = 0;
		data->dial = DIAL_IDLE;
	} else {
		t->confirmed.dial_sources &= s->alarm_mask;
	}
	memcpy(data->reading, s->reading, sizeof(s->reading));
	memcpy(data->raw_mv, s->raw_mv, sizeof(s->raw_mv));
	memcpy(data->input, s->input, sizeof(s->input));
	data->remote_alarm = s->remote_alarm;
	data->access_granted = s->access_granted;
	data->enabled = s->enabled;
	data->alarm_mask = s->alarm_mask;
	data->fault = s->fault;
	data->beep = s->beep;
	data->beep_testing = s->beep_testing;
	data->fan = s->fan;
	data->work_status = s->work_status;
	data->vehicle = s->vehicle;
	data->position.utc = time(NULL);
	s->incident = data->incident;
	s->ready = data->ready = true;
	watch = t->control.adc_watch;
	if (watch)
		t->control.adc_watch--;
	dropped = t->reports.dropped;
	if (t->platform.enabled && changed)
		queue_report(t);
	dropped = t->reports.dropped != dropped ? t->reports.dropped : 0;
	pthread_mutex_unlock(&t->lock);

	report_inputs(in, old, s, t->demo);
	if (s->remote_alarm != old->remote_alarm)
		log_info("报警", "0x8811 remote_alarm=%d local_mask=0x%X", s->remote_alarm,
			 s->alarm_mask);
	if (watch)
		observe_adc(in, s, t->demo, watch);
	if (s->beep_testing != old->beep_testing)
		log_info("蜂鸣器", "%s", s->beep_testing ? "进入试鸣" :
			 alarm_active(s) ? "试鸣转入报警" : "试鸣结束");
	if (old->ready && (old->fan != s->fan || report_beep(old) != report_beep(s)))
		log_info("联动", "事件 #%u 蜂鸣器=%s 风扇=%s%s", s->incident,
			 s->beep < 0 ? "不可用" : s->beep ? "开" : "关",
			 s->fan < 0 ? "不可用" : s->fan ? "开" : "关",
			 t->demo ? "（模拟）" : "（控制状态）");
	if (dropped && (dropped == 1 || dropped % REPORT_CAPACITY == 0))
		log_warn("上报", "队列已满，累计丢弃最早的 %u 条变化记录", dropped);
}

void *monitor_worker(void *arg)
{
	struct terminal *t = arg;
	struct settings config;
	unsigned int version = 0;
	struct outputs out = { .motor = -1, .buzzer = -1, .applied_rate = -1 };
	struct inputs inputs;
	struct snapshot s = snapshot(t);
	int adc = -1;
	bool vehicle_error = false;

	outputs_open(&out, t->demo);

	while (!stopping(t)) {
		struct snapshot old = s;
		bool run_fan;

		/* 两轮采样之间切换配置，整轮使用相同的输入路径和阈值。 */
		if (read_settings(t, &config, &version)) {
			inputs_init(&inputs, &config, t->demo);
			init_limits(t, &inputs);
			configure_beep(&out, &config, t->demo);
			if (!t->demo) {
				if (adc < 0)
					adc = inputs_open(&inputs);
				configure_fan(&out, &config);
			}
			pthread_mutex_lock(&t->lock);
			t->control.fan_available = t->demo || out.motor >= 0;
			pthread_mutex_unlock(&t->lock);
		}
		sample_inputs(t, &inputs, adc, &s);
		run_fan = prepare_outputs(t, &s, old.alarm_mask);
		if (t->demo) {
			s.beep = alarm_active(&s) || s.beep_testing;
			s.fan = run_fan;
		} else {
			drive_outputs(&out, &s, run_fan);
		}
		const char *vehicle_path = setting(&config, VEHICLE_INPUT);
		bool valid = read_vehicle(vehicle_path, &s.vehicle);
		if (vehicle_path && !valid && !vehicle_error)
			log_warn("采集", "VEHICLE_INPUT 读取或格式错误，已停用车辆附加项");
		if (valid && vehicle_error)
			log_info("采集", "VEHICLE_INPUT 车辆采集恢复");
		vehicle_error = vehicle_path && !valid;
		publish_sample(t, &s, &inputs, &old);
		usleep(200000);
	}
	outputs_close(&out);
	inputs_close(adc);
	return NULL;
}
