#include "suite.h"
#include "monitor/alarm.h"
#include "monitor/inputs.h"
#include <hal/adc.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

/* thresholds：为监测测试写入一组完整的模拟阈值。 */
static void thresholds(struct terminal *t)
{
	command(t, "set ALCOHOL_TRIP high:700");
	command(t, "set GAS_TRIP high:1500");
	command(t, "set LIGHT_TRIP low:300");
	command(t, "set TEMP_MIN_MC -10000");
	command(t, "set TEMP_MAX_MC 20000");
}

/* 不打开板载设备，检查实际板型映射和默认通道冲突判定。 */
static void board_channels(void)
{
	struct terminal t = { .lock = PTHREAD_MUTEX_INITIALIZER };
	struct inputs in;

	thresholds(&t);
	inputs_init(&in, &t.draft, false);
	assert(ADC_COUNT == 3 && in.enabled == ADC_MASK);
	assert((in.configured & ADC_MASK) == ADC_MASK);
	assert(adc_channel(ADC_SMOKE) == 5);
	assert(in.low[LIGHT] == 300 && in.high[ALCOHOL] == 700 && in.high[GAS] == 1500);
#ifdef CONFIG_FS6818M4
	assert(adc_channel(ADC_LIGHT) == 6 && adc_channel(ADC_ALCOHOL) == 7);
	assert(in.usable == ADC_MASK);
#else
	assert(adc_channel(ADC_LIGHT) == 1 && !adc_supported(ADC_ALCOHOL));
	assert(in.usable == (BIT_OF(LIGHT) | BIT_OF(GAS)));
#endif
	pthread_mutex_destroy(&t.lock);
}

static void inputs(void)
{
	struct terminal t = { .lock = PTHREAD_MUTEX_INITIALIZER, .demo = true,
		.simulated_enabled = ADC_MASK, .simulated = {500, 500, 500} };
	struct inputs in;
	struct snapshot s = {0};
	thresholds(&t);
	command(&t, "set WORK_LIMIT_SEC 60");
	command(&t, "apply");
	inputs_init(&in, &t.settings, true);
	t.control.work_start = now_ms();
	sample_inputs(&t, &in, -1, &s);
	assert(!s.alarm_mask && !s.fault);
	assert(!simulate_sample(&t, "light", "1801"));
	assert(!simulate_sample(&t, "h2s", "2"));
	assert(!simulate_sample(&t, "flame", "100"));
	assert(simulate_sample(&t, "alcohol", "700"));
	assert(simulate_sample(&t, "gas", "1500"));
	assert(simulate_sample(&t, "light", "300"));
	sample_inputs(&t, &in, -1, &s);
	assert(s.alarm_mask == ADC_MASK && !s.fault);
	assert(simulate_sample(&t, "light", "err"));
	assert(simulate_sample(&t, "ch4", "1"));
	assert(simulate_sample(&t, "h2s", "1"));
	assert(simulate_sample(&t, "temp", "-10001"));
	t.control.work_start -= 60000;
	sample_inputs(&t, &in, -1, &s);
	assert(s.alarm_mask == BIT_OF(SENSOR_COUNT) - 1 && s.fault && s.reading[LIGHT] == NO_READING);
	assert(simulate_sample(&t, "light", "301"));
	assert(simulate_sample(&t, "temp", "20000"));
	t.control.work_start = now_ms();
	sample_inputs(&t, &in, -1, &s);
	assert(s.alarm_mask == (BIT_OF(ALCOHOL) | BIT_OF(GAS) | BIT_OF(METHANE) | BIT_OF(SULFIDE)));
	assert(!s.fault);
	pthread_mutex_destroy(&t.lock);
}

static void adc_range(void)
{
	int fds[2], raw[] = {0, 4095, 4096, -1};
	double volts;

	assert(pipe(fds) == 0);
	assert(write(fds[1], raw, sizeof(raw)) == (ssize_t)sizeof(raw));
	close(fds[1]);
	assert(adc_read_voltage(fds[0], &volts) == 0 && volts == 0);
	assert(adc_read_voltage(fds[0], &volts) == 0 && volts > 1.799 && volts < 1.8);
	assert(adc_read_voltage(fds[0], &volts) < 0 && errno == ERANGE);
	assert(adc_read_voltage(fds[0], &volts) < 0 && errno == ERANGE);
	assert(adc_read_voltage(fds[0], &volts) < 0 && errno == EIO);
	close(fds[0]);
}

static void analog_filter(void)
{
	struct terminal t = { .lock = PTHREAD_MUTEX_INITIALIZER, .demo = true,
		.simulated_enabled = ADC_MASK, .simulated = {900, 456, 500} };
	struct inputs in;
	struct snapshot s = {0};

	inputs_init(&in, &t.settings, true);
	sample_inputs(&t, &in, -1, &s);
	assert(s.reading[ALCOHOL] == 456 && !s.alarm_mask);
	assert(simulate_sample(&t, "alcohol", "1800"));
	assert(simulate_sample(&t, "gas", "0"));
	sample_inputs(&t, &in, -1, &s);
	assert(s.reading[ALCOHOL] == 456 && s.raw_mv[ALCOHOL] == 1800);
	assert(s.reading[GAS] == 500 && s.raw_mv[GAS] == 0);
	assert(s.alarm_mask == BIT_OF(ALCOHOL)); /* 即便显示平滑，越界当轮报警。 */
	assert(simulate_sample(&t, "alcohol", "456"));
	sample_inputs(&t, &in, -1, &s);
	assert(s.alarm_mask == BIT_OF(ALCOHOL));
	sample_inputs(&t, &in, -1, &s);
	assert(s.alarm_mask == BIT_OF(ALCOHOL));
	sample_inputs(&t, &in, -1, &s);
	assert(s.reading[ALCOHOL] == 456 && s.reading[GAS] == 0 && !s.alarm_mask);
	assert(simulate_sample(&t, "gas", "1500"));
	sample_inputs(&t, &in, -1, &s);
	assert(s.reading[GAS] == 0 && s.alarm_mask == BIT_OF(GAS));
	sample_inputs(&t, &in, -1, &s);
	assert(s.reading[GAS] == 1500);
	assert(simulate_sample(&t, "gas", "err"));
	sample_inputs(&t, &in, -1, &s);
	assert(s.reading[GAS] == NO_READING && s.fault && s.alarm_mask == BIT_OF(GAS));
	assert(simulate_sample(&t, "gas", "381"));
	sample_inputs(&t, &in, -1, &s);
	assert(s.reading[GAS] == 381 && !s.fault && !s.alarm_mask);
	pthread_mutex_destroy(&t.lock);
}

static void alcohol_hysteresis(void)
{
	struct terminal t = { .lock = PTHREAD_MUTEX_INITIALIZER, .demo = true,
		.simulated_enabled = ADC_MASK, .simulated = {900, 446, 500} };
	struct inputs in;
	struct snapshot s = {0};
	/* 两次回升后遇到回差区、重新越线或缺测，都必须从头统计。 */
	const int noise[] = {429, 431, 430, 432, 439, 440, 446, 439, 440, 440,
			     420, 446, 440, NO_READING, 440, 440};
	size_t i;
	command(&t, "set ALCOHOL_TRIP low:430");
	inputs_init(&in, &t.draft, true);
	sample_inputs(&t, &in, -1, &s);
	t.simulated[ALCOHOL] = 431;
	sample_inputs(&t, &in, -1, &s);
	assert(!s.alarm_mask);
	t.simulated[ALCOHOL] = 430;
	sample_inputs(&t, &in, -1, &s);
	assert(s.alarm_mask == BIT_OF(ALCOHOL) && s.reading[ALCOHOL] == 431);
	for (i = 0; i < sizeof(noise) / sizeof(noise[0]); ++i) {
		t.simulated[ALCOHOL] = noise[i];
		sample_inputs(&t, &in, -1, &s);
		assert(s.alarm_mask == BIT_OF(ALCOHOL));
	}
	sample_inputs(&t, &in, -1, &s);
	assert(!s.alarm_mask);
	command(&t, "set ALCOHOL_TRIP high:700");
	inputs_init(&in, &t.draft, true);
	t.simulated[ALCOHOL] = 700;
	sample_inputs(&t, &in, -1, &s);
	t.simulated[ALCOHOL] = 691;
	for (i = 0; i < 5; ++i) {
		sample_inputs(&t, &in, -1, &s);
		assert(s.alarm_mask == BIT_OF(ALCOHOL));
	}
	t.simulated[ALCOHOL] = 690;
	for (i = 1; i <= 3; ++i) {
		sample_inputs(&t, &in, -1, &s);
		assert(!!s.alarm_mask == (i < 3));
	}
	assert(alcohol_clear_mv(&(struct input_status){.low = 1797, .high = INT_MAX}) == 1800);
	assert(alcohol_clear_mv(&(struct input_status){.low = INT_MIN, .high = 3}) == 0);
	pthread_mutex_destroy(&t.lock);
}

static void external_inputs(void)
{
	static const char *const names[] = {
		"LIGHT_INPUT", "ALCOHOL_INPUT", "GAS_INPUT",
		"CH4_INPUT", "H2S_INPUT", "TEMP_INPUT"
	};
	static const char *const values[] = { "100", "501", "1700", "0", "1", "-2000" };
	char paths[WORK_TIME][64];
	struct inputs in;
	struct terminal t = { .lock = PTHREAD_MUTEX_INITIALIZER };
	struct snapshot s = {0};
	int i;
	thresholds(&t);
	for (i = 0; i < WORK_TIME; ++i) {
		int fd;
		strcpy(paths[i], "test-input-XXXXXX");
		fd = mkstemp(paths[i]);
		assert(fd >= 0 && dprintf(fd, "%s\n", values[i]) > 0);
		close(fd);
		{
			char line[128];
			snprintf(line, sizeof(line), "set %s %s", names[i], paths[i]);
			command(&t, line);
		}
	}
	command(&t, "apply");
	inputs_init(&in, &t.settings, false);
	sample_inputs(&t, &in, -1, &s);
	assert(!s.fault && s.reading[TEMPERATURE] == -2000);
	assert(s.alarm_mask == (BIT_OF(LIGHT) | BIT_OF(GAS) | BIT_OF(SULFIDE)));
	{
		int fd = open(paths[GAS], O_WRONLY | O_TRUNC);
		assert(fd >= 0 && dprintf(fd, "99999999910\n") > 0);
		close(fd);
		sample_inputs(&t, &in, -1, &s);
		assert(s.fault && s.reading[GAS] == NO_READING && (s.alarm_mask & BIT_OF(GAS)));
	}
	strcpy(t.draft.value[ALCOHOL_INPUT], paths[LIGHT]);
	command(&t, "apply");
	inputs_init(&in, &t.settings, false);
	sample_inputs(&t, &in, -1, &s);
	assert(s.fault && s.reading[LIGHT] == NO_READING && s.reading[ALCOHOL] == NO_READING);
	assert(s.alarm_mask & BIT_OF(LIGHT));
	for (i = 0; i < WORK_TIME; ++i)
		unlink(paths[i]);
	pthread_mutex_destroy(&t.lock);
}

static void alarm_transitions(void)
{
	unsigned int gas = BIT_OF(GAS), temp = BIT_OF(TEMPERATURE);
	unsigned int work = BIT_OF(WORK_TIME);
	struct snapshot s = { .work_status = 1 };
	int count = 0;

	/* 作业异常不转风扇；温度异常需要风扇，新增环境报警要单独触发拨号事件。 */
	evaluate_alarms(&s, &count);
	assert(s.alarm_mask == REMOTE_WORK && !fan_required(0, s.alarm_mask, false));
	s.work_status = 2;
	evaluate_alarms(&s, &count);
	assert(s.alarm_mask == REMOTE_WORK && !fan_required(0, s.alarm_mask, false));
	s.work_status = 0;
	evaluate_alarms(&s, &count);
	assert(!s.alarm_mask && !fan_required(0, work, false));
	assert(fan_required(work, work | temp, false));
	assert(starts_incident(temp, temp | gas, false));
	assert(!starts_incident(gas, gas | temp, false));

	/* 同一报警接受关风扇；新增危险源必须覆盖之前的关闭指令。 */
	assert(!fan_required(gas, gas, true));
	assert(!starts_incident(gas, gas, true));
	assert(fan_required(gas, gas | temp, true));
	assert(starts_incident(gas, gas | temp, true));
}

void test_monitor(void)
{
	board_channels();
	inputs();
	adc_range();
	analog_filter();
	alcohol_hysteresis();
	external_inputs();
	alarm_transitions();
}
