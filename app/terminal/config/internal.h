#ifndef TERMINAL_CONFIG_INTERNAL_H
#define TERMINAL_CONFIG_INTERNAL_H

#include "core/terminal.h"

/* 配置内部接口。apply_settings 在同一锁区校验并发布完整配置。 */
/* 固定硬件项返回编译时路径，可编辑项返回 NULL。 */
const char *fixed_device(enum setting_key key);
/* 判断配置项是否包含需要脱敏的身份信息。 */
bool setting_is_private(enum setting_key key);
/* 校验并写入一项配置草稿。 */
bool set_option(struct settings *s, const char *name, const char *value);
/* 校验多个配置项之间的约束关系。 */
bool validate_group(const struct settings *s);
/* 在共享锁内应用完整配置和平台状态。 */
bool apply_settings(struct terminal *t, struct platform_config *next);
/* 将已应用配置原子写入运行时配置文件。 */
bool save_settings(const struct terminal *t);
/* 返回当前模式对应的配置文件名。 */
const char *settings_filename(const struct terminal *t);

#endif
