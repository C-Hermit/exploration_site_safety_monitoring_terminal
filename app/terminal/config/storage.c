/* 实板和模拟配置文件分开，加载失败时整组回退。 */
#include "config/internal.h"
#include "platform/platform_config.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

/* settings_filename：选择实板或模拟模式的配置文件名。 */
const char *settings_filename(const struct terminal *t)
{
	return t->demo ? "terminal.demo.conf" : "terminal.conf";
}

/* load_settings：读取配置文件并回退到默认配置。 */
void load_settings(struct terminal *t)
{
	char file[PATH_MAX], line[SETTING_SIZE + 64];
	FILE *fp = NULL;
	bool valid = true, loaded = false;
	unsigned int row = 0;

	if (program_file(file, settings_filename(t))) {
		fp = fopen(file, "r");
		if (!fp && errno != ENOENT)
			log_fail("配置", errno, "读取 %s 失败，使用默认配置", file);
		else if (!fp)
			log_info("配置", "未找到 %s，使用默认配置", settings_filename(t));
	}
	if (fp) {
		loaded = true;
		while (fgets(line, sizeof(line), fp)) {
			char *value = strchr(line, '=');
			++row;
			if (!value || (!strchr(line, '\n') && !feof(fp))) {
				valid = false;
				break;
			}
			*value++ = '\0';
			value[strcspn(value, "\r\n")] = '\0';
			/* 仅在载入旧文件时跳过已移除的设备。旧阈值不能用于光强判断。 */
			/* 旧版显示标定项只在加载时忽略，保留同一文件中的身份和报警阈值。 */
			if (!strcasecmp(line, "LIGHT_CAL") || !strcasecmp(line, "ALCOHOL_CAL") ||
			    !strcasecmp(line, "GAS_CAL"))
				continue;
			if (!strcasecmp(line, "RELAY_DEVICE") || !strcasecmp(line, "RELAY_VALUE") ||
			    !strcasecmp(line, "FLAME_INPUT") || !strcasecmp(line, "FLAME_TRIP") ||
			    !strcasecmp(line, "FAN_DEVICE") || !strcasecmp(line, "KEY_DEVICE") ||
			    !strcasecmp(line, "AT_DEVICE") || !strcasecmp(line, "GPS_DEVICE"))
				continue;
			if (!set_option(&t->draft, line, value)) {
				valid = false;
				break;
			}
		}
		if (ferror(fp)) {
			log_fail("配置", errno, "读取 %s 失败", file);
			valid = false;
		} else if (!valid) {
			log_error("配置", "%s 第 %u 行配置无效", file, row);
		}
		fclose(fp);
	}
	struct platform_config next;
	bool configured = prepare_platform(&t->draft, t->demo, &next);
	if (!valid || !configured || !apply_settings(t, &next)) {
		log_error("配置", "配置文件无效，已整组忽略，使用本地默认配置");
		memset(&t->draft, 0, sizeof(t->draft));
		if (prepare_platform(&t->draft, t->demo, &next))
			apply_settings(t, &next);
	} else if (loaded) {
		log_info("配置", "已读取 %s", settings_filename(t));
	}
}

/* 文件含设备身份和允许拨打的号码。以私有权限写临时文件，成功后原子替换。 */
bool save_settings(const struct terminal *t)
{
	char file[PATH_MAX], temp[PATH_MAX];
	int fd, i, error = 0;
	const char *step = "写入";

	if (!program_file(file, settings_filename(t)) ||
	    snprintf(temp, sizeof(temp), "%s.XXXXXX", file) >= (int)sizeof(temp)) {
		log_error("配置", "保存失败，无法定位程序目录或路径过长");
		return false;
	}
	fd = mkstemp(temp);
	if (fd < 0) {
		log_fail("配置", errno, "保存失败，无法为 %s 创建临时文件", file);
		return false;
	}
	for (i = 0; i < SETTING_COUNT; ++i) {
		const char *value;
		if (fixed_device(i))
			continue;
		value = setting(&t->settings, i);
		if (value && dprintf(fd, "%s=%s\n", setting_name(i), value) < 0) {
			error = errno;
			break;
		}
	}
	if (!error && fsync(fd)) {
		step = "同步";
		error = errno;
	}
	if (close(fd) && !error) {
		step = "关闭";
		error = errno;
	}
	if (!error) {
		if (rename(temp, file) == 0)
			return true;
		step = "替换";
		error = errno;
	}
	unlink(temp);
	log_fail("配置", error, "保存失败，%s %s 时出错", step, file);
	return false;
}
