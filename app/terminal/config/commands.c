/* 配置命令只在控制台线程执行；显示身份信息时隐藏号码。 */
#include "config/internal.h"
#include "config/defaults.h"
#include "platform/platform_config.h"
#include <stdio.h>
#include <string.h>

/* settings_help：输出配置命令和配置项说明。 */
void settings_help(void)
{
	puts("set <配置项> <值>     暂存设置，也支持 set 配置项=值，值为 - 时清除\n"
	     "config               查看当前配置和待应用项，号码仅显示尾号\n"
	     "apply / discard      应用全部修改 / 放弃未应用的修改\n"
	     "save                 保存已应用配置，下次启动自动读取\n"
	     "  PLATFORM_PROTOCOL v21|lab，PLATFORM_IP IPv4，PLATFORM_PORT 1~65535\n"
	     "  TERMINAL_PHONE 11或12位，TERMINAL_ID 12位，ALLOWED_PHONE 获准的测试号码\n"
	     "  风扇、键盘、AT、GPS 设备路径由硬件型号固定，不能修改\n"
	     "  FAN_RATE 1~255      风扇 DAC 给定值\n"
	     "  BEEP_HZ 100~4000    蜂鸣器频率，默认 4000 Hz\n"
	     "  DISPLAY_ORDER normal|reverse 数码管位序，默认 normal\n"
	     "  LIGHT_TRIP / ALCOHOL_TRIP / GAS_TRIP high:毫伏或low:毫伏\n"
	     "  LIGHT_INPUT / ALCOHOL_INPUT / GAS_INPUT 外部采集文件\n"
	     "  VEHICLE_INPUT        车辆和通信状态采集文件（可选）\n"
	     "  CH4_INPUT / H2S_INPUT / TEMP_INPUT 探测器或温度文件\n"
	     "  TEMP_MIN_MC / TEMP_MAX_MC 毫摄氏度，WORK_LIMIT_SEC 作业秒数");
}

/* print_value：按配置项类型输出配置值，并隐藏敏感号码。 */
static void print_value(enum setting_key key, const char *v)
{
	if (!*v)
		printf("未设置");
	else if (setting_is_private(key))
		printf("****%s", strlen(v) > 4 ? v + strlen(v) - 4 : "");
	else
		printf("%s", v);
}

/* show_settings：显示当前已生效配置和待应用配置。 */
static void show_settings(const struct terminal *t)
{
	int i;
	flockfile(stdout);
	printf("当前平台 %s %s:%u，%s\n", t->platform.v21 ? "v21" : "lab",
	       t->platform.ip, t->platform.port, t->platform.enabled ? "已启用" : "本地监测");
	for (i = 0; i < SETTING_COUNT; ++i) {
		const char *active = t->settings.value[i];
		const char *draft = t->draft.value[i];
		if (i > ALLOWED_PHONE && i != DISPLAY_ORDER && i != BEEP_HZ && !*active && !*draft)
			continue;
		printf("%s = ", setting_name(i));
		if (!*active && i == PLATFORM_PROTOCOL)
			printf("v21（默认）");
		else if (!*active && i == PLATFORM_IP && *t->platform.ip)
			printf("%s（默认）", t->platform.ip);
		else if (!*active && i == PLATFORM_PORT && t->platform.port)
			printf("%u（默认）", t->platform.port);
		else if (fixed_device(i))
			printf("%s（固定）", active);
		else if (!*active && i == FAN_RATE)
			printf("%d（默认）", TERMINAL_DEFAULT_FAN_RATE);
		else if (!*active && i == BEEP_HZ)
			printf("%d（默认）", TERMINAL_DEFAULT_BEEP_HZ);
		else if (!*active && i == DISPLAY_ORDER)
			printf("normal（默认）");
		else
			print_value(i, active);
		if (strcmp(active, draft)) {
			printf("  待应用 -> ");
			print_value(i, draft);
		}
		putchar('\n');
	}
	funlockfile(stdout);
}

bool settings_command(struct terminal *t, const char *command, char *args)
{
	if (!strcmp(command, "set")) {
		char *value = args ? strpbrk(args, " \t=") : NULL;
		if (!value) {
			log_error("配置", "用法 set <配置项> <值>");
			return true;
		}
		*value++ = '\0';
		value += strspn(value, " \t=");
		if (set_option(&t->draft, args, value))
			log_info("配置", "%s 已暂存%s，输入 apply 生效", args, !strcmp(value, "-") ? "清除请求" : "");
		return true;
	}
	if (strcmp(command, "apply") && strcmp(command, "discard") &&
	    strcmp(command, "config") && strcmp(command, "save"))
		return false;
	if (args) {
		log_error("配置", "%s 命令不带参数", command);
	} else if (!strcmp(command, "config")) {
		show_settings(t);
	} else if (!strcmp(command, "discard")) {
		t->draft = t->settings;
		log_info("配置", "已放弃未应用的修改");
	} else if (!strcmp(command, "apply")) {
		struct platform_config next;
		if (!prepare_platform(&t->draft, t->demo, &next) || !apply_settings(t, &next))
			log_error("配置", "应用失败，保留原配置");
		else {
			log_info("配置", "配置已应用，版本 %u，%s", t->version,
				 t->platform.enabled ? "平台已启用" : "本地监测");
		}
	} else if (memcmp(&t->settings, &t->draft, sizeof(t->draft))) {
		log_warn("配置", "尚有未应用的修改，请先 apply 或 discard");
	} else if (save_settings(t)) {
		log_info("配置", "已保存 %s", settings_filename(t));
	}
	return true;
}
