#include "ui/ui.h"
#include "core/terminal.h"
#include <hal/led.h>
#include <errno.h>
#include <stdio.h>
#include <unistd.h>

struct pulse { enum led_color color; int on_ms, off_ms; };
static const struct pulse startup[] = { {LED_GREEN, 200, 300} };
static const struct pulse normal[] = { {LED_GREEN, 200, 1000} };
static const struct pulse warning[] = {
	{LED_RED, 100, 50}, {LED_RED, 100, 50},
	{LED_GREEN, 100, 50}, {LED_GREEN, 100, 50},
	{LED_BLUE, 100, 50}, {LED_BLUE, 100, 350}
};
static const struct pulse degraded[] = {
	{LED_RED, 300, 200}, {LED_GREEN, 300, 200}, {LED_BLUE, 300, 200}
};

/* 环境报警优先快闪。网络、定位故障通过控制台状态和日志提示。 */
enum mode select_mode(const struct snapshot *s, int64_t uptime)
{
	if (s->alarm_mask & DIAL_ALARMS)
		return ALARM;
	if (s->alarm_mask)
		return (!s->online || s->gps == 0) ? DEGRADED : ALARM;
	if (!s->ready || uptime < 500)
		return STARTING;
	return (s->fault || s->gps == 0) ? DEGRADED : NORMAL;
}

/* 按进入当前模式后的总时间取模，单次线程调度延迟不会累积到下一轮灯效。 */
int active_color(enum mode mode, int64_t elapsed)
{
	const struct pulse *p;
	int count, i, period = 0;
	switch (mode) {
	case STARTING: p = startup; count = 1; break;
	case NORMAL: p = normal; count = 1; break;
	case ALARM: p = warning; count = sizeof(warning) / sizeof(*p); break;
	default: p = degraded; count = sizeof(degraded) / sizeof(*p); break;
	}
	for (i = 0; i < count; ++i)
		period += p[i].on_ms + p[i].off_ms;
	elapsed %= period;
	for (i = 0; i < count; ++i) {
		if (elapsed < p[i].on_ms)
			return p[i].color;
		elapsed -= p[i].on_ms + p[i].off_ms;
		if (elapsed < 0)
			break;
	}
	return -1;
}

static int all_off(struct led_device *dev)
{
	int i, result = 0;
	for (i = 0; i < LED_COUNT; ++i)
		if (led_set(dev, i, false) < 0)
			result = -1;
	return result;
}

static void led_failed(struct terminal *t, const char *operation)
{
	log_fail("指示灯", errno, "%s 失败", operation);
	pthread_mutex_lock(&t->lock);
	/* 仅当故障改变上报位时补报；环境报警的闪光请求不因此撤销。 */
	bool was_flashing = report_flash(&t->data);
	t->data.led = -1;
	if (was_flashing != report_flash(&t->data) && t->platform.enabled && t->platform.v21)
		queue_report(t);
	pthread_mutex_unlock(&t->lock);
}

void *indicator_worker(void *arg)
{
	struct terminal *t = arg;
	struct led_device dev;
	int last = -1;
	int64_t boot = now_ms(), since = boot;
	enum mode mode = STARTING;

	if (!t->demo) {
		if (led_open(&dev) < 0) {
			led_failed(t, "led_open (/sys/class/leds 或 /dev/led)");
			return NULL;
		}
		if (all_off(&dev) < 0) {
			led_failed(t, "led_init");
			led_close(&dev);
			return NULL;
		}
		log_info("指示灯", "使用 %s", dev.sysfs ? "/sys/class/leds" : "/dev/led");
		since = boot = now_ms();
	}
	while (!stopping(t)) {
		struct snapshot s = snapshot(t);
		int64_t now = now_ms();
		enum mode next = select_mode(&s, now - boot);
		int color;

		if (mode != next) {
			mode = next;
			since = now;
			pthread_mutex_lock(&t->lock);
			t->data.led = mode;
			pthread_mutex_unlock(&t->lock);
			if (mode == DEGRADED)
				log_warn("指示灯", "三色慢闪，%s%s%s",
					 s.alarm_mask && !s.online ? "报警上报离线 " : "",
					 s.gps == 0 ? "GPS 未定位 " : "",
					 s.fault ? "采集或输出异常，输入 info 查看详情" : "");
			else
				log_info("指示灯", "%s", mode == ALARM ? "报警快闪" : "正常绿闪");
		}
		color = active_color(mode, now - since);
		if (!t->demo && color != last) {
			if ((last >= 0 && led_set(&dev, last, false) < 0) ||
			    (color >= 0 && led_set(&dev, color, true) < 0)) {
				led_failed(t, dev.sysfs ? "写入 /sys/class/leds" : "写入 /dev/led");
				break;
			}
			last = color;
		}
		usleep(5000);
	}
	if (!t->demo) {
		all_off(&dev);
		led_close(&dev);
	}
	return NULL;
}
