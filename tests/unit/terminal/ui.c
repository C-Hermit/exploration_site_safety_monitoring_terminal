#include "suite.h"
#include "ui/ui.h"
#include <hal/led.h>
#include <string.h>

/* indicators：验证 LED 模式和颜色时序计算。 */
static void indicators(void)
{
	struct snapshot s = { .gps = -1 };
	int ms;
	assert(select_mode(&s, 5000) == STARTING);
	s.ready = true;
	assert(select_mode(&s, 499) == STARTING);
	assert(select_mode(&s, 500) == NORMAL);
	s.alarm_mask = BIT_OF(LIGHT);
	assert(select_mode(&s, 500) == ALARM);
	s.online = true;
	assert(select_mode(&s, 500) == ALARM);
	s.gps = 0;
	assert(select_mode(&s, 500) == ALARM);
	s.alarm_mask = BIT_OF(TEMPERATURE);
	assert(select_mode(&s, 500) == DEGRADED);
	s.alarm_mask = 0;
	assert(select_mode(&s, 500) == DEGRADED);
	for (ms = 0; ms < 3000; ++ms) {
		int w = ms % 1200;
		int color = w < 300 ? LED_RED : w < 600 ? LED_GREEN : LED_BLUE;
		assert(active_color(STARTING, ms) == (ms % 500 < 200 ? LED_GREEN : -1));
		assert(active_color(NORMAL, ms) == (w < 200 ? LED_GREEN : -1));
		assert(active_color(ALARM, ms) == (w < 850 && w % 150 < 100 ? color : -1));
		color = (ms / 500) % 3;
		assert(active_color(DEGRADED, ms) == (ms % 500 < 300 ? color : -1));
	}
}

static void pages(void)
{
	struct panel p = { .advance = 3000 };
	struct snapshot s = { .enabled = ADC_MASK, .ready = true, .beep = -1, .led = -1,
		.position = { .lon = -122.4194, .lat = 37.7749 }, .gps = 1 };
	const int pages[] = { LIGHT, ALCOHOL, GAS, LONGITUDE_PAGE, LATITUDE_PAGE };
	char digits[9];
	int i;

	assert(PAGE_COUNT == 5);
	assert(LONGITUDE_PAGE == 3 && LATITUDE_PAGE == 4);
	assert(!panel_format(digits, LIGHT, NO_READING) && !strcmp(digits, "01      "));
	assert(!panel_format(digits, ALCOHOL, 456) && !strcmp(digits, "02   456"));
	assert(!panel_format(digits, GAS, 0) && !strcmp(digits, "03     0"));
	assert(panel_value(&s, LONGITUDE_PAGE) == -12242);
	assert(panel_value(&s, LATITUDE_PAGE) == 3777);
	assert(!panel_format(digits, LONGITUDE_PAGE, panel_value(&s, LONGITUDE_PAGE)) &&
	       !strcmp(digits, "04-12242"));
	assert(!panel_format(digits, LATITUDE_PAGE, panel_value(&s, LATITUDE_PAGE)) &&
	       !strcmp(digits, "05  3777"));
	assert(panel_format(digits, PAGE_COUNT, 0) < 0);

	s.gps = 0;
	assert(panel_value(&s, LONGITUDE_PAGE) == NO_READING);
	s.gps = 1;
	s.position.lat = 91.0;
	assert(panel_value(&s, LATITUDE_PAGE) == NO_READING);
	s.position.lat = 37.7749;
	s.enabled &= ~BIT_OF(GAS);
	s.reading[GAS] = 1;
	assert(panel_value(&s, GAS) == NO_READING);
	assert(panel_value(&s, LONGITUDE_PAGE) == -12242);

	for (i = 1; i <= PAGE_COUNT; ++i) {
		panel_step(&p, '#', 100 + i);
		assert(p.page == i % PAGE_COUNT);
	}
	for (i = 1; i <= PAGE_COUNT; ++i) {
		panel_step(&p, '*', 200 + i);
		assert(p.page == PAGE_COUNT - i);
	}
	panel_step(&p, '#', 5000);
	assert(p.page == ALCOHOL && p.manual_until == 15000);
	panel_step(&p, '9', 6000);
	assert(p.page == ALCOHOL && p.manual_until == 15000);
	s.reading[ALCOHOL] = 423;
	panel_step(&p, 0, 14999);
	assert(p.page == ALCOHOL && !panel_format(digits, p.page, panel_value(&s, p.page)));
	assert(!strcmp(digits, "02   423"));
	panel_step(&p, 0, 15000);
	assert(p.page == LIGHT && !p.manual_until && p.advance == 18000);

	s.enabled = 0;
	for (i = 0; i < PAGE_COUNT; ++i) {
		panel_step(&p, 0, 17999 + 3000 * i);
		assert(p.page == pages[i]);
		if (p.page < ADC_COUNT)
			assert(panel_value(&s, p.page) == NO_READING);
		else
			assert(panel_value(&s, p.page) != NO_READING);
		panel_step(&p, 0, 18000 + 3000 * i);
		assert(p.page == pages[(i + 1) % PAGE_COUNT]);
	}
}

void test_ui(void)
{
	indicators();
	pages();
}
