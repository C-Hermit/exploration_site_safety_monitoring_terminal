#ifndef TERMINAL_SETTINGS_H
#define TERMINAL_SETTINGS_H

#include <stdbool.h>
#include <stddef.h>
#include <limits.h>

/* 配置键同时用于串口命令和持久化文件。新增键时同步更新 options.c 的说明表。 */
enum setting_key {
	PLATFORM_PROTOCOL, PLATFORM_IP, PLATFORM_PORT, TERMINAL_PHONE, TERMINAL_ID,
	FAN_DEVICE, FAN_RATE, KEY_DEVICE, AT_DEVICE, GPS_DEVICE, ALLOWED_PHONE,
	LIGHT_INPUT, ALCOHOL_INPUT, GAS_INPUT, CH4_INPUT, H2S_INPUT, TEMP_INPUT,
	LIGHT_TRIP, ALCOHOL_TRIP, GAS_TRIP,
	TEMP_MIN_MC, TEMP_MAX_MC, WORK_LIMIT_SEC, DISPLAY_ORDER, BEEP_HZ, VEHICLE_INPUT,
	SETTING_COUNT
};

#define SETTING_SIZE 256
struct settings {
	char value[SETTING_COUNT][SETTING_SIZE];
};

struct terminal;

/* 空串表示未设置。指针只在所属配置副本有效期间使用。 */
static inline const char *setting(const struct settings *s, enum setting_key key)
{
	return s->value[key][0] ? s->value[key] : NULL;
}

/* 返回配置项的持久化名称。 */
const char *setting_name(enum setting_key key);
/* 读取配置文件并应用配置，失败时回退到默认配置。 */
void load_settings(struct terminal *t);
/* 分发配置相关的控制台命令。 */
bool settings_command(struct terminal *t, const char *command, char *args);
/* 输出配置命令和配置项帮助。 */
void settings_help(void);
/* 按版本向工作线程复制一份完整配置。 */
bool read_settings(struct terminal *t, struct settings *local, unsigned int *version);

#endif
