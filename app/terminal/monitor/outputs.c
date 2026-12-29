/* 负责蜂鸣器和风扇的实际设备操作，自动联动策略见 alarm.c。 */
#include "monitor/outputs.h"
#include "monitor/monitor.h"
#include "config/defaults.h"
#include <hal/beep.h>
#include <hal/fan.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

/* outputs_open：打开蜂鸣器设备并初始化执行器状态。 */
bool outputs_open(struct outputs *out, bool demo)
{
	if (demo)
		return true;
	out->buzzer = beep_open();
	if (out->buzzer < 0) {
		log_fail("蜂鸣器", errno, "打开 /dev/beep 失败");
		return false;
	}
	log_info("蜂鸣器", "/dev/beep 已打开");
	return true;
}

void outputs_close(struct outputs *out)
{
	fan_close(out->motor);
	if (out->buzzer >= 0)
		close(out->buzzer);
	out->motor = out->buzzer = -1;
}

/* 只设置频率，不启动蜂鸣器。旧模块不支持新命令时保留原有开关能力。 */
void configure_beep(struct outputs *out, const struct settings *config, bool demo)
{
	const char *value = setting(config, BEEP_HZ);
	int hz = value ? atoi(value) : TERMINAL_DEFAULT_BEEP_HZ;

	if (out->beep_hz == hz || (!demo && out->buzzer < 0))
		return;
	if (!demo && beep_set_hz(out->buzzer, hz) < 0) {
		log_fail("蜂鸣器", errno, "未能设置 %d Hz，保留原频率，请检查并重新加载 beep_driver.ko", hz);
		return;
	}
	out->beep_hz = hz;
	log_info("蜂鸣器", "目标频率 %d Hz%s", hz, demo ? "（模拟）" : "");
}

void configure_fan(struct outputs *out, const struct settings *config)
{
	const char *device = setting(config, FAN_DEVICE);
	const char *rate = setting(config, FAN_RATE);

	out->rate = rate ? atoi(rate) : TERMINAL_DEFAULT_FAN_RATE;
	if (!device)
		device = TERMINAL_DEFAULT_FAN_DEVICE;
	/* 改变速率或平台设置时保留已打开的电机，避免先停再启。 */
	if (out->motor >= 0 && !strcmp(out->device, device))
		return;
	fan_close(out->motor);
	strcpy(out->device, device);
	out->motor = fan_open(device);
	out->applied_rate = out->motor < 0 ? -1 : 0;
	out->fan_error = out->motor < 0 ? errno : 0;
	if (out->motor < 0)
		log_fail("风扇", out->fan_error, "%s 打开或初始停机失败，检查驱动和 D12/D13", device);
	else
		log_info("风扇", "%s 已打开，初始停机成功，启动给定值 %d/255", device, out->rate);
}

void drive_outputs(struct outputs *out, struct snapshot *s, bool run_fan)
{
	bool sound = alarm_active(s) || s->beep_testing;
	int target = run_fan ? out->rate : 0;

	if (out->buzzer >= 0 && s->beep != (int)sound) {
		if (beep_set_enabled(out->buzzer, sound) < 0) {
			int error = errno;
			if (error != out->beep_error)
				log_fail("蜂鸣器", error, "/dev/beep %s失败", sound ? "开启" : "关闭");
			out->beep_error = error;
			s->beep = -1;
		} else {
			out->beep_error = 0;
			s->beep = sound;
		}
	}

	/* 在状态或速率变化时写电机。若 I2C 失败则报告不可用，下轮继续重试。 */
	if (out->motor >= 0 && out->applied_rate != target) {
		if (fan_set_rate(out->motor, target) < 0) {
			int error = errno;
			if (error != out->fan_error)
				log_fail("风扇", error, "%s 电机控制失败，目标值 %d/255", out->device, target);
			out->fan_error = error;
			out->applied_rate = -1;
		} else {
			if (out->applied_rate > 0 && target > 0)
				log_info("风扇", "给定值从 %d 调到 %d/255", out->applied_rate, target);
			out->fan_error = 0;
			out->applied_rate = target;
		}
	}
	s->fan = out->applied_rate < 0 ? -1 : (int)run_fan;
	if (s->beep < 0 || s->fan < 0)
		s->fault = true;
}

/* 命令只提交试转请求。风扇仍由监测线程控制，不阻塞命令行或报警。 */
void request_fan_test(struct terminal *t)
{
	const char *message;
	pthread_mutex_lock(&t->lock);
	if (!t->control.fan_available || !t->data.ready || t->data.fan < 0)
		message = "风扇不可用，请检查 dc_motor_driver 和 /dev/dc_motor";
	else if (alarm_active(&t->data) || t->control.fan_on || t->data.fan || t->control.fan_test_until)
		message = "正在报警或风扇已开启，未启动试转";
	else {
		t->control.fan_test_until = now_ms() + 3000;
		message = "已提交风扇试转请求，3 秒后自动结束";
	}
	pthread_mutex_unlock(&t->lock);
	log_info("风扇", "%s", message);
}

void request_beep_test(struct terminal *t)
{
	const char *reason = NULL;
	pthread_mutex_lock(&t->lock);
	if (!t->data.ready || t->data.beep < 0)
		reason = "蜂鸣器不可用，请检查 /dev/beep";
	else if (alarm_active(&t->data) || t->data.beep || t->control.beep_test_until)
		reason = "正在报警或试鸣，未重复启动";
	else
		t->control.beep_test_until = now_ms() + 1000;
	pthread_mutex_unlock(&t->lock);
	if (reason)
		log_warn("蜂鸣器", "%s", reason);
	else
		log_info("蜂鸣器", "已提交试鸣请求，约 1 秒后结束%s", t->demo ? "（模拟）" : "");
}
