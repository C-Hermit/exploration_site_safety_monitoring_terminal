#include "monitor/inputs.h"
#include "monitor/alarm.h"
#include <hal/adc.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

/* 显式对应串口配置与板载通道，改变显示顺序不会把阈值套到另一只传感器上。 */
static const struct {
	const char *name;
	enum setting_key input;
	enum adc_sensor channel;
	enum setting_key trip;
} sources[WORK_TIME] = {
	[LIGHT]       = {"light",   LIGHT_INPUT,   ADC_LIGHT,   LIGHT_TRIP},
	[ALCOHOL]     = {"alcohol", ALCOHOL_INPUT, ADC_ALCOHOL, ALCOHOL_TRIP},
	[GAS]         = {"gas",     GAS_INPUT,     ADC_SMOKE,   GAS_TRIP},
	[METHANE]     = {.name = "ch4",  .input = CH4_INPUT},
	[SULFIDE]     = {.name = "h2s",  .input = H2S_INPUT},
	[TEMPERATURE] = {.name = "temp", .input = TEMP_INPUT},
};

const char *input_setting(int i)
{
	if (i < ADC_COUNT)
		return setting_name(sources[i].trip);
	return i == TEMPERATURE ? "TEMP_MIN_MC 和 TEMP_MAX_MC" : "WORK_LIMIT_SEC";
}

void input_origin(const struct inputs *in, int i, bool demo, char *text, size_t size)
{
	if (i == WORK_TIME)
		snprintf(text, size, "本地计时");
	else if (demo)
		snprintf(text, size, "模拟");
	else if (in->path[i])
		snprintf(text, size, "%s", in->path[i]);
	else if (i < ADC_COUNT && adc_supported(sources[i].channel))
		snprintf(text, size, "/dev/adc ADC%d", adc_channel(sources[i].channel));
	else
		snprintf(text, size, "%s", setting_name(sources[i].input));
}

static bool integer(const char *text, int min, int max, int *value)
{
	char *end;
	long n;
	if (!text || !*text)
		return false;
	errno = 0;
	n = strtol(text, &end, 10);
	if (errno || *end || n < min || n > max)
		return false;
	*value = (int)n;
	return true;
}

static bool valid_input(int i, const char *text, int *value)
{
	if (i < ADC_COUNT)
		return integer(text, 0, 1800, value);
	if (i == TEMPERATURE)
		return integer(text, -99999, 999998, value);
	return integer(text, 0, 1, value);
}

bool simulate_sample(struct terminal *t, const char *name, const char *text)
{
	int i, value = NO_READING;
	for (i = 0; i < WORK_TIME; ++i)
		if (!strcmp(name, sources[i].name))
			break;
	if (i == WORK_TIME || (strcmp(text, "err") && !valid_input(i, text, &value)))
		return false;
	pthread_mutex_lock(&t->lock);
	t->simulated[i] = value;
	t->simulated_enabled |= BIT_OF(i);
	pthread_mutex_unlock(&t->lock);
	return true;
}

/* 同一个文件或 ADC 引脚不能同时代表两路独立探测器。 */
static bool unique_channel(const struct inputs *in, int index)
{
	int i;
	if (!in->path[index] && (index >= ADC_COUNT || !adc_supported(sources[index].channel))) {
		log_error("采集", "%s 无可用板载通道，请配置 %s", sensor_name(index), setting_name(sources[index].input));
		return false;
	}
	for (i = 0; i < WORK_TIME; ++i) {
		if (i == index)
			continue;
		if (in->path[index]) {
			if (in->path[i] && !strcmp(in->path[index], in->path[i])) {
				if (i < index)
					log_error("采集", "%s 和 %s 使用了同一路径 %s",
						  setting_name(sources[index].input), setting_name(sources[i].input),
						  in->path[i]);
				return false;
			}
		} else if (i < ADC_COUNT && !in->path[i] &&
			   adc_channel(sources[i].channel) == adc_channel(sources[index].channel)) {
			if (i < index)
				log_error("采集", "%s 和 %s 共用 ADC%d，已禁用两路",
					  sensor_name(index), sensor_name(i), adc_channel(sources[i].channel));
			return false;
		}
	}
	return true;
}

int inputs_open(struct inputs *in)
{
	int i;
	for (i = 0; i < ADC_COUNT; ++i)
		if (!in->path[i] && (in->usable & BIT_OF(i))) {
			int fd = adc_open(ADC_SMOKE);
			if (fd < 0)
				in->adc_error = errno;
			else
				log_info("采集", "/dev/adc 已打开");
			return fd;
		}
	return -1;
}

void inputs_close(int fd)
{
	if (fd >= 0)
		close(fd);
}

void inputs_init(struct inputs *in, const struct settings *config, bool demo)
{
	int i, min, max;
	memset(in, 0, sizeof(*in));
	in->enabled = ADC_MASK;
	for (i = 0; i < SENSOR_COUNT; i++) {
		in->low[i] = INT_MIN;
		in->high[i] = INT_MAX;
	}
	if (!demo) {
		for (i = 0; i < WORK_TIME; ++i) {
			in->path[i] = setting(config, sources[i].input);
			if (in->path[i])
				in->enabled |= BIT_OF(i);
		}
		for (i = 0; i < WORK_TIME; ++i) {
			if (!(in->enabled & BIT_OF(i)))
				continue;
			if (unique_channel(in, i))
				in->usable |= BIT_OF(i);
		}
	}
	for (i = 0; i < ADC_COUNT; i++) {
		const char *text = setting(config, sources[i].trip);
		if (!text && demo)
			text = "high:1200";
		if (text && ((!strncmp(text, "high:", 5) && integer(text + 5, 0, 1800, &in->high[i])) ||
			     (!strncmp(text, "low:", 4) && integer(text + 4, 0, 1800, &in->low[i]))))
			in->configured |= BIT_OF(i);
	}

	/* CH4 和 H2S 来自独立报警触点，1 表示报警。 */
	in->configured |= BIT_OF(METHANE) | BIT_OF(SULFIDE);
	in->high[METHANE] = in->high[SULFIDE] = 1;
	if (demo && !setting(config, TEMP_MIN_MC) && !setting(config, TEMP_MAX_MC)) {
		min = 0;
		max = 40000;
	} else if (!integer(setting(config, TEMP_MIN_MC), -99999, 999998, &min) ||
		   !integer(setting(config, TEMP_MAX_MC), -99999, 999998, &max) || min > max) {
		min = 1;
		max = 0;
	}
	if (min <= max) {
		/* 通用判断使用 <= 和 >=，故将温度允许区间向两端各扩一格再比较。 */
		in->low[TEMPERATURE] = min - 1;
		in->high[TEMPERATURE] = max + 1;
		in->configured |= BIT_OF(TEMPERATURE);
	}
	if (setting(config, WORK_LIMIT_SEC)) {
		in->enabled |= BIT_OF(WORK_TIME);
		if (integer(setting(config, WORK_LIMIT_SEC), 1, 999998, &in->high[WORK_TIME]))
			in->configured |= BIT_OF(WORK_TIME);
		else
			log_error("配置", "WORK_LIMIT_SEC 应是 1 到 999998 之间的秒数");
	}
}

static int missing(struct input_status *status, const char *reason, int error)
{
	status->problem = reason;
	status->error = error;
	return NO_READING;
}

static int read_input(int fd, struct inputs *in, int i, struct input_status *status)
{
	char text[32];
	ssize_t n;
	int value, error;

	if (!(in->usable & BIT_OF(i)))
		return missing(status, in->path[i] ? "输入路径冲突" : i >= ADC_COUNT ? "无板载通道" :
			       (adc_supported(sources[i].channel) ? "ADC 通道冲突" : "无板载通道"), 0);
	if (!in->path[i]) {
		double volts;
		if (fd < 0)
			return missing(status, "ADC 设备未打开", in->adc_error);
		if (adc_select(fd, sources[i].channel) < 0)
			return missing(status, "切换 ADC 通道失败", errno);
		/* 光强和酒精共用 ADC 转换器。切到酒精通道后先做一次建立转换，
		 * 再读同一通道作为本轮样本，避免前一通道残留影响高阻输入。 */
		if (i == ALCOHOL) {
			if (adc_read_voltage(fd, &volts) < 0)
				return missing(status, "酒精 ADC 首次转换失败", errno);
			in->alcohol_first_mv = (int)(volts * 1000 + 0.5);
		}
		if (adc_read_voltage(fd, &volts) < 0)
			return missing(status, "ADC 读取失败", errno);
		return (int)(volts * 1000 + 0.5);
	}
	fd = open(in->path[i], O_RDONLY | O_NONBLOCK);
	if (fd < 0)
		return missing(status, "打开输入文件失败", errno);
	n = read(fd, text, sizeof(text));
	error = errno;
	close(fd);
	if (n < 0)
		return missing(status, "读取输入文件失败", error);
	if (!n)
		return missing(status, "输入文件为空", 0);
	if (n == (ssize_t)sizeof(text) || memchr(text, '\0', n))
		return missing(status, "输入过长或包含空字节", 0);
	while (n && (text[n - 1] == '\n' || text[n - 1] == '\r'))
		n--;
	text[n] = '\0';
	if (!valid_input(i, text, &value))
		return missing(status, i < ADC_COUNT ? "需要 0~1800 mV 整数" :
			       i == TEMPERATURE ? "温度需要 -99999~999998 毫摄氏度整数" :
			       "数字触点需要 0 或 1", 0);
	return value;
}

/* 取最近三个有效样本的中值，隔离单次尖峰。首个样本填充窗口，无需等待凑满。
 * 缺测必须立即显示不可用，并清掉历史，防止恢复时显示断线前的数据。
 */
static int filtered_mv(struct adc_history *h, int current)
{
	int a = h->older, b = h->previous;

	if (current == NO_READING) {
		h->initialized = false;
		return NO_READING;
	}
	if (!h->initialized) {
		h->older = h->previous = current;
		h->initialized = true;
		return current;
	}
	h->older = b;
	h->previous = current;
	if (a > b) {
		int tmp = a;
		a = b;
		b = tmp;
	}
	if (current < a)
		return a;
	return current > b ? b : current;
}

/* 每轮只取一次平台意图；ADC 文件和设备 I/O 不持共享锁。 */
void sample_inputs(struct terminal *t, struct inputs *in, int adc, struct snapshot *s)
{
	int i;
	int64_t elapsed;
	int min, max;
	bool limits;
	in->alcohol_first_mv = NO_READING;
	s->enabled = in->enabled;
	pthread_mutex_lock(&t->lock);
	elapsed = (now_ms() - t->control.work_start) / 1000;
	s->work_status = t->control.remote_work;
	s->remote_alarm = t->control.remote_alarm;
	s->access_granted = t->control.access_granted;
	limits = t->control.temp_limits;
	min = t->control.temp_min_mc;
	max = t->control.temp_max_mc;
	if (t->demo) {
		s->enabled |= t->simulated_enabled;
		memcpy(s->reading, t->simulated, sizeof(s->reading));
	}
	pthread_mutex_unlock(&t->lock);

	for (i = 0; i < SENSOR_COUNT; ++i) {
		struct input_status *status = &s->input[i];
		int v;
		*status = (struct input_status){0};
		if (!(s->enabled & BIT_OF(i)))
			continue;
		status->configured = (in->configured & BIT_OF(i)) != 0;
		status->low = in->low[i];
		status->high = in->high[i];
		if (i == TEMPERATURE && limits) {
			status->configured = true;
			status->low = min - 1;
			status->high = max + 1;
		}
		if (i == WORK_TIME)
			s->reading[i] = elapsed > 999998 ? 999998 : (int)elapsed;
		else if (!t->demo)
			s->reading[i] = read_input(adc, in, i, status);
		v = s->reading[i];
		if (i < ADC_COUNT) {
			if (v < 0 || v > 1800)
				v = NO_READING;
			s->raw_mv[i] = v;
			s->reading[i] = filtered_mv(&in->history[i], v);
		}
		if (v == NO_READING && !status->problem)
			status->problem = t->demo ? "模拟缺测" : "读数超出范围";
	}
	evaluate_alarms(s, &in->alcohol_clear_count);
}
