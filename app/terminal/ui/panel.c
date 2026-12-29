#include "ui/ui.h"
#include "config/defaults.h"
#include "monitor/inputs.h"
#include <hal/zlg72128.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

static const char *const labels[PAGE_COUNT] = {
	"光强", "酒精", "气体/烟雾", "经度", "纬度"
};

/* 仅前三页映射到 ADC 传感器。 */
static int sensor_index(int page)
{
	return page >= 0 && page < ADC_COUNT ? page : -1;
}

/* GPS 坐标页按 0.01° 编码，负值保留符号。 */
static int coordinate_value(const struct snapshot *s, double degrees, int limit)
{
	double magnitude;
	int value;
	if (s->gps != 1 || degrees < -limit || degrees > limit)
		return NO_READING;
	magnitude = degrees < 0 ? -degrees : degrees;
	value = (int)(magnitude * 100.0 + 0.5);
	return degrees < 0 ? -value : value;
}

/* 缺省值仅用于显示。停用输入后，快照可能仍保留上次的读数。 */
int panel_value(const struct snapshot *s, int page)
{
	int i;

	if (page < 0 || page >= PAGE_COUNT)
		return NO_READING;
	i = sensor_index(page);
	if (i >= 0)
		return s->enabled & BIT_OF(i) ? s->reading[i] : NO_READING;

	switch (page) {
	case LONGITUDE_PAGE: return coordinate_value(s, s->position.lon, 180);
	case LATITUDE_PAGE: return coordinate_value(s, s->position.lat, 90);
	default: return NO_READING;
	}
}

static bool fits_display(int page, int v)
{
	if (v == NO_READING)
		return false;
	if (page < ADC_COUNT)
		return v >= 0 && v <= 1800;
	if (page == LONGITUDE_PAGE)
		return v >= -18000 && v <= 18000;
	if (page == LATITUDE_PAGE)
		return v >= -9000 && v <= 9000;
	return false;
}

static void print_page(const struct snapshot *s, int page)
{
	int v = panel_value(s, page), i = sensor_index(page);
	const char *unit = "", *detail = "";
	if (page == LONGITUDE_PAGE || page == LATITUDE_PAGE) {
		const char *name = page == LONGITUDE_PAGE ? "经度" : "纬度";
		if (!fits_display(page, v))
			printf("%02d %s: --（GPS 未定位或坐标不可用）\n", page + 1, name);
		else {
			int magnitude = v < 0 ? -v : v;
			printf("%02d %s: %s%d.%02d°（数码管按 0.01° 显示）\n", page + 1, name,
			       v < 0 ? "-" : "", magnitude / 100, magnitude % 100);
		}
		return;
	}
	if (!fits_display(page, v)) {
		const char *reason;
		if (i >= 0 && !(s->enabled & BIT_OF(i)))
			reason = "未配置";
		else if (v == NO_READING && i >= 0)
			reason = "采集失败或尚无读数";
		else if (v == NO_READING || (i < 0 && v < 0))
			reason = "设备或状态不可用";
		else
			reason = "超出显示范围";
		printf("%02d %s: %d（缺省，%s）\n", page + 1, labels[page], PANEL_DEFAULT, reason);
		return;
	}
	if (i >= 0) {
		unit = " mV";
		if (s->alarm_mask & BIT_OF(i)) detail = "报警";
	}
	if (i >= 0 && s->raw_mv[i] != v) {
		printf("%02d %s: %d mV%s%s（本轮采样 %d mV）\n", page + 1, labels[page],
		       v, *detail ? " " : "", detail, s->raw_mv[i]);
	} else {
		printf("%02d %s: %d%s%s%s\n", page + 1, labels[page], v, unit, *detail ? " " : "", detail);
	}
}

/* info 和手动翻页共用显示逻辑，三路模拟量与数码管使用相同的毫伏值。 */
void print_info(const struct snapshot *s)
{
	int i;
	flockfile(stdout);
	for (i = 0; i < PAGE_COUNT; ++i)
		print_page(s, i);
	if (s->alarm_mask)
		printf("报警事件 %u，报警掩码 0x%02X\n", s->incident, s->alarm_mask);
	if (s->remote_alarm)
		puts("平台样品箱门报警 0x8811 已开启");
	if (s->work_status)
		puts(s->work_status == 1 ? "平台报警，疲劳驾驶" : "平台报警，野外超时作业");
	if (s->gps == 1)
		printf("GPS 坐标：经度 %.6f°，纬度 %.6f°\n", s->position.lon, s->position.lat);
	printf("其他状态：报警=%d，蜂鸣器=%d，风扇=%d，网络=%d，GPS=%d，指示灯=%d，拨号=%d\n",
	       alarm_active(s), s->beep, s->fan, s->online, s->gps, s->led, s->dial);
	print_input_status(s);
	funlockfile(stdout);
}

/* 保留两位页码。空格熄灭对应数码位，实际为零时最右侧仍显示 0。 */
int panel_format(char digits[9], int page, int v)
{
	int n;
	if (page < 0 || page >= PAGE_COUNT) {
		errno = EINVAL;
		return -1;
	}
	if (fits_display(page, v))
		n = snprintf(digits, 9, "%02d%6d", page + 1, v);
	else
		n = snprintf(digits, 9, "%02d      ", page + 1);
	if (n != 8) {
		errno = ERANGE;
		return -1;
	}
	return 0;
}

/* 页序与读数无关。手动浏览全部页面，轮显按传感器编号映射回固定页码。 */
void panel_step(struct panel *p, int key, int64_t now)
{
	if (key == '*' || key == '#') {
		int delta = key == '*' ? -1 : 1;
		p->page = (p->page + delta + PAGE_COUNT) % PAGE_COUNT;
		p->manual_until = now + 10000;
		return;
	}
	if (p->manual_until) {
		if (now < p->manual_until)
			return;
		p->manual_until = 0;
		p->page = LIGHT;
		p->advance = now + 3000;
	} else if (now >= p->advance) {
		p->page = (p->page + 1) % PAGE_COUNT;
		p->advance = now + 3000;
	}
}

void *panel_worker(void *arg)
{
	struct terminal *t = arg;
	struct panel p = { .advance = now_ms() + 3000 };
	const char *device = TERMINAL_FIXED_KEY_DEVICE;
	bool reversed = false, warned_legacy = false;
	int keys = -1, display = -1, previous = -1, last = NO_READING;
	if (!t->demo) {
		keys = zlg_keypad_open_nonblocking(device);
		if (keys < 0)
			log_fail("键盘", errno, "打开 %s 失败，请核对 i2cKEY 事件节点", device);
		else
			log_info("键盘", "%s 已打开", device);
		display = zlg_display_open();
		if (display < 0)
			log_fail("数码管", errno, "打开 /dev/zlg72128-0 失败");
		else
			log_info("数码管", "/dev/zlg72128-0 已打开");
	}
	while (!stopping(t)) {
		struct snapshot s;
		int key = 0, v;
		bool reverse;
		pthread_mutex_lock(&t->lock);
		reverse = !strcmp(t->settings.value[DISPLAY_ORDER], "reverse");
		if (t->keys.count) {
			key = t->keys.items[t->keys.head];
			t->keys.head = (t->keys.head + 1) % NAV_CAPACITY;
			t->keys.count--;
		}
		s = t->data;
		pthread_mutex_unlock(&t->lock);
		if (!key && keys >= 0) {
			struct zlg_key event;
			if (zlg_read_key(keys, &event) == 0) {
				if (event.pressed)
					key = event.symbol ? event.symbol : ' ';
			} else if (errno != EAGAIN && errno != EWOULDBLOCK) {
				log_fail("键盘", errno, "读取 %s 失败", device);
				close(keys);
				keys = -1;
			}
		}
		panel_step(&p, key, now_ms());
		v = panel_value(&s, p.page);
		if (display >= 0 && (p.page != previous || v != last || reverse != reversed)) {
			char digits[9];
			int result = panel_format(digits, p.page, v);
			if (!result)
				result = zlg_display_frame(display, digits, reverse);
			if (result < 0) {
				log_fail("数码管", errno, "写入 /dev/zlg72128-0 第 %02d 页失败", p.page + 1);
				close(display);
				display = -1;
			} else if (result > 0 && !warned_legacy) {
				log_warn("数码管", "驱动仅支持逐位刷新，请更新并重新加载 key-zlg72128.ko");
				warned_legacy = true;
			}
			previous = p.page;
			last = v;
			reversed = reverse;
		}
		/* 自动轮显不写控制台，避免冲掉正在输入的命令。 */
		if (key == '*' || key == '#')
			print_page(&s, p.page);
		usleep(50000);
	}
	if (keys >= 0) close(keys);
	if (display >= 0) close(display);
	return NULL;
}
