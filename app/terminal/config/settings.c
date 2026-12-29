/* 配置只在主线程校验后发布；工作线程按版本获取完整副本。 */
#include "config/internal.h"
#include <stdio.h>
#include <string.h>

/* 只在版本变化时复制。设备线程持有自己的副本，不会读到被覆盖的路径。 */
bool read_settings(struct terminal *t, struct settings *local, unsigned int *version)
{
	bool changed;
	pthread_mutex_lock(&t->lock);
	changed = *version != t->version;
	if (changed) {
		*local = t->settings;
		*version = t->version;
	}
	pthread_mutex_unlock(&t->lock);
	return changed;
}

/* 校验草稿，补齐固定设备路径后一次发布，避免运行中切换硬件。 */
bool apply_settings(struct terminal *t, struct platform_config *next)
{
	struct settings *settings = &t->draft;
	struct platform_config platform = *next;
	bool switch_server;
	int i;

	if (!validate_group(settings))
		return false;
	for (i = 0; i < SETTING_COUNT; ++i) {
		const char *path = fixed_device(i);
		if (path)
			strcpy(settings->value[i], path);
	}
	pthread_mutex_lock(&t->lock);
	platform.version = t->platform.version;
	switch_server = !t->version || platform.enabled != t->platform.enabled ||
			platform.v21 != t->platform.v21 || platform.port != t->platform.port ||
			strcmp(platform.ip, t->platform.ip) ||
			memcmp(platform.identity, t->platform.identity, sizeof(platform.identity));
	if (switch_server && t->upload.path[0]) {
		pthread_mutex_unlock(&t->lock);
		log_error("配置", "路径上传中，请在任务结束后再切换平台");
		return false;
	}
	if (switch_server) {
		platform.version++;
		t->platform = platform;
		t->data.online = false;
		snprintf(t->network_status, sizeof(t->network_status), "%s",
			 platform.enabled ? "等待连接和应答" : "未启用，请核对平台地址、端口及终端身份");
		t->modem.phone[0] = '\0';
		t->modem.phone_error[0] = '\0';
		t->control.fan_off = t->control.fan_on = false;
		t->control.remote_work = 0;
		t->control.remote_alarm = false;
		t->control.access_granted = false;
		t->control.temp_limits = false;
		t->reports = (struct report_queue){0};
		t->confirmed = (struct confirmed_reports){0};
	}
	t->modem.local_gps = !t->demo;
	if (!t->version || (switch_server && t->demo)) {
		t->data.gps = t->demo ? -1 : 0;
		t->data.gps_fault = false;
		t->data.gps_reason = t->demo ? NULL : "等待串口定位";
		t->data.position = (struct position){0};
	}
	t->settings = *settings;
	t->version++;
	pthread_mutex_unlock(&t->lock);
	if (switch_server) {
		if (platform.enabled)
			log_info("平台", "%s %s:%u 已启用，等待平台确认",
				 platform.v21 ? "V2.1" : "lab", platform.ip, platform.port);
		else
			log_info("平台", "仅本地监测，未启用平台连接");
	}
	return true;
}
