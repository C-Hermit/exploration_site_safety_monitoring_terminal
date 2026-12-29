#include "suite.h"
#include "config/defaults.h"
#include <string.h>

/* test_config：验证配置草稿、校验、应用和版本读取流程。 */
void test_config(void)
{
	struct terminal t = { .lock = PTHREAD_MUTEX_INITIALIZER };
	struct settings copy;
	unsigned int version = 0;
	struct platform_config platform;
	assert(prepare_platform(&t.draft, false, &platform) && !platform.enabled && !platform.ip[0] && !platform.port);
	command(&t, "set PLATFORM_PROTOCOL v21");
	command(&t, "set PLATFORM_IP=192.0.2.10");
	assert(prepare_platform(&t.draft, false, &platform) && !platform.enabled);
	command(&t, "set PLATFORM_PORT 18080");
	command(&t, "set TERMINAL_PHONE 12345678901");
	command(&t, "apply");
	assert(!t.version && !t.platform.enabled);
	command(&t, "set TERMINAL_ID 111122223333");
	command(&t, "set FAN_RATE 180");
	command(&t, "set KEY_DEVICE /dev/input/event6");
	command(&t, "set AT_DEVICE /dev/ttyUSB9");
	command(&t, "set GPS_DEVICE /dev/ttyUSB9");
	command(&t, "set FAN_DEVICE /dev/relay");
	command(&t, "set ALLOWED_PHONE 12345678901");
	command(&t, "apply");
	assert(t.platform.enabled && t.platform.v21 && t.modem.local_gps);
	assert(!strcmp(t.platform.ip, "192.0.2.10") && t.platform.port == 18080);
	assert(!memcmp(t.platform.identity, "\x01\x23\x45\x67\x89\x01\x11\x11\x22\x22\x33\x33", 12));
	assert(read_settings(&t, &copy, &version) && !read_settings(&t, &copy, &version));
	assert(!strcmp(setting(&copy, KEY_DEVICE), TERMINAL_FIXED_KEY_DEVICE));
	assert(!strcmp(setting(&copy, FAN_DEVICE), TERMINAL_DEFAULT_FAN_DEVICE));
	assert(!strcmp(setting(&copy, FAN_RATE), "180"));
	assert(!strcmp(setting(&copy, AT_DEVICE), TERMINAL_FIXED_AT_DEVICE));
	assert(!strcmp(setting(&copy, GPS_DEVICE), TERMINAL_FIXED_GPS_DEVICE));
	assert(!strcmp(setting(&copy, ALLOWED_PHONE), "12345678901"));
	assert(!t.modem.phone[0]); /* 本地允许号码不能代替平台下发的报警号码。 */
	command(&t, "set FAN_RATE 0");
	command(&t, "set FAN_RATE 256");
	command(&t, "set PLATFORM_PORT 65536");
	command(&t, "set TERMINAL_ID abc");
	command(&t, "set ALLOWED_PHONE 12;ATD");
	command(&t, "set GPS_DEVICE /dev/ttyUSB9");
	assert(!memcmp(&t.draft, &t.settings, sizeof(t.draft)));
	command(&t, "set PLATFORM_PORT 19999");
	assert(t.platform.port == 18080);
	command(&t, "discard");
	assert(!memcmp(&t.draft, &t.settings, sizeof(t.draft)));
	command(&t, "set TEMP_MIN_MC 100");
	command(&t, "apply");
	assert(t.version == version && !setting(&t.settings, TEMP_MIN_MC));
	command(&t, "discard");
	command(&t, "set GPS_DEVICE -");
	command(&t, "apply");
	assert(t.modem.local_gps && t.data.gps == 0);
	pthread_mutex_destroy(&t.lock);
}
