/* 配置项字典、格式检查及跨字段约束。 */
#include "config/internal.h"
#include "config/defaults.h"
#include <arpa/inet.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

enum format { PROTOCOL, ADDRESS, PORT, SIM, ID, DEVICE, RATE, PATH, PHONE, TRIP, TEMP, DURATION, ORDER, HZ_VALUE };
struct option {
	const char *name;
	enum format format;
	const char *device;
};

#define OPTION(key, type) [key] = { #key, type, NULL }
#define FIXED(key, path) [key] = { #key, DEVICE, path }
static const struct option options[SETTING_COUNT] = {
	OPTION(PLATFORM_PROTOCOL, PROTOCOL), OPTION(PLATFORM_IP, ADDRESS), OPTION(PLATFORM_PORT, PORT),
	OPTION(TERMINAL_PHONE, SIM), OPTION(TERMINAL_ID, ID), OPTION(ALLOWED_PHONE, PHONE),
	FIXED(FAN_DEVICE, TERMINAL_DEFAULT_FAN_DEVICE), OPTION(FAN_RATE, RATE),
	FIXED(KEY_DEVICE, TERMINAL_FIXED_KEY_DEVICE), FIXED(AT_DEVICE, TERMINAL_FIXED_AT_DEVICE),
	FIXED(GPS_DEVICE, TERMINAL_FIXED_GPS_DEVICE),
	OPTION(LIGHT_INPUT, PATH), OPTION(ALCOHOL_INPUT, PATH), OPTION(GAS_INPUT, PATH),
	OPTION(CH4_INPUT, PATH), OPTION(H2S_INPUT, PATH), OPTION(TEMP_INPUT, PATH),
	OPTION(LIGHT_TRIP, TRIP), OPTION(ALCOHOL_TRIP, TRIP), OPTION(GAS_TRIP, TRIP),
	OPTION(TEMP_MIN_MC, TEMP), OPTION(TEMP_MAX_MC, TEMP),
	OPTION(WORK_LIMIT_SEC, DURATION), OPTION(DISPLAY_ORDER, ORDER), OPTION(BEEP_HZ, HZ_VALUE),
	OPTION(VEHICLE_INPUT, PATH)
};

/* 设备路径只从这里取得，不接受命令或旧配置覆盖。 */
const char *fixed_device(enum setting_key key)
{
	return options[key].device;
}

/* setting_name：返回配置项的持久化名称。 */
const char *setting_name(enum setting_key key)
{
	return options[key].name;
}

/* setting_is_private：判断配置项是否包含需要脱敏的身份信息。 */
bool setting_is_private(enum setting_key key)
{
	enum format f = options[key].format;
	return f == SIM || f == ID || f == PHONE;
}

/* digits：判断字符串是否只包含指定数量的十进制数字。 */
static bool digits(const char *text, size_t min, size_t max)
{
	size_t n = strlen(text);
	return n >= min && n <= max && strspn(text, "0123456789") == n;
}

/* number：将完整字符串解析为指定范围内的整数。 */
static bool number(const char *text, long min, long max)
{
	char *end;
	long value;

	errno = 0;
	value = strtol(text, &end, 10);
	return !errno && end != text && !*end && value >= min && value <= max;
}

/* valid_value：按配置项格式校验一个候选值。 */
static bool valid_value(enum format format, const char *v)
{
	struct in_addr addr;
	switch (format) {
	case PROTOCOL: return !strcmp(v, "v21") || !strcmp(v, "lab");
	case ORDER: return !strcmp(v, "normal") || !strcmp(v, "reverse");
	case ADDRESS: return strlen(v) < 16 && inet_pton(AF_INET, v, &addr) == 1;
	case PORT: return digits(v, 1, 5) && number(v, 1, 65535);
	case SIM: return digits(v, 11, 12);
	case ID: return digits(v, 12, 12);
	case PHONE: return digits(v + (*v == '+'), 3, 15);
	case DEVICE: return false;
	case PATH: return *v != '\0';
	case TEMP: return number(v, -99999, 999998);
	case DURATION: return number(v, 1, 999998);
	case RATE: return digits(v, 1, 3) && number(v, 1, 255);
	case HZ_VALUE: return digits(v, 3, 4) && number(v, TERMINAL_MIN_BEEP_HZ, TERMINAL_MAX_BEEP_HZ);
	case TRIP:
		return (!strncmp(v, "high:", 5) && number(v + 5, 0, 1800)) ||
		       (!strncmp(v, "low:", 4) && number(v + 4, 0, 1800));
	}
	return false;
}

static const char *const expected[] = {
	[PROTOCOL] = "v21 或 lab", [ADDRESS] = "IPv4 地址，例如 127.0.0.1",
	[PORT] = "1~65535 的整数", [SIM] = "11 或 12 位数字", [ID] = "12 位数字",
	[RATE] = "1~255 的整数",
	[PATH] = "非空文件路径", [PHONE] = "3~15 位数字，可带前导 +",
	[TRIP] = "high:毫伏或 low:毫伏，范围 0~1800",
	[TEMP] = "-99999~999998 的整数，单位 m°C", [DURATION] = "1~999998 的整数，单位秒",
	[ORDER] = "normal 或 reverse", [HZ_VALUE] = "100~4000 的整数，单位 Hz"
};

/* 文件加载与串口输入复用同一套检查。错误提示不回显完整手机号。 */
bool set_option(struct settings *s, const char *name, const char *value)
{
	int i;
	for (i = 0; i < SETTING_COUNT; i++)
		if (!strcasecmp(name, options[i].name))
			break;
	if (i == SETTING_COUNT) {
		log_error("配置", "未知配置项，请输入 help 查看支持的名称");
		return false;
	}
	if (fixed_device(i)) {
		log_error("配置", "%s 是固定硬件路径，不能通过命令修改", options[i].name);
		return false;
	}
	if (!value || strlen(value) >= SETTING_SIZE || strpbrk(value, "\r\n\t") ||
	    (strcmp(value, "-") && !valid_value(options[i].format, value))) {
		log_error("配置", "%s 格式错误，要求%s，原值未变", options[i].name,
			  value && strlen(value) >= SETTING_SIZE ? "少于 256 字节" : expected[options[i].format]);
		return false;
	}
	memset(s->value[i], 0, SETTING_SIZE);
	if (strcmp(value, "-"))
		strcpy(s->value[i], value);
	return true;
}

bool validate_group(const struct settings *s)
{
	const char *min = setting(s, TEMP_MIN_MC), *max = setting(s, TEMP_MAX_MC);
	if ((min || max) && (!min || !max || atoi(min) > atoi(max))) {
		log_error("配置", "须同时配置温度上下限，且下限不能高于上限");
		return false;
	}
	return true;
}
