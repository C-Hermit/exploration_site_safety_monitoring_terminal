#define _GNU_SOURCE
#include "platform/track/track.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* to_utc：校验本地时间并转换为 UTC 时间戳。 */
static bool to_utc(const char *date, const char *clock, time_t *utc)
{
	struct tm tm = {0};
	int d = atoi(date), h = atoi(clock);
	char actual[16];
	tm.tm_year = 100 + d / 10000;
	tm.tm_mon = d / 100 % 100 - 1;
	tm.tm_mday = d % 100;
	tm.tm_hour = h / 10000;
	tm.tm_min = h / 100 % 100;
	tm.tm_sec = h % 100;
	/* timegm 会自动修正无效日期。先反向核对原文，再把北京时间转换为 UTC。 */
	*utc = timegm(&tm);
	if (*utc == (time_t)-1 || strftime(actual, sizeof(actual), "%y%m%d%H%M%S", &tm) != 12 ||
	    strncmp(actual, date, 6) || strcmp(actual + 6, clock))
		return false;
	*utc -= 8 * 3600;
	return true;
}

/* 返回 0 跳过首行表头，1 表示一条有效坐标，-1 表示数据错误。 */
int parse_point(const char *line, struct position *p, bool first)
{
	char date[8], clock[8], extra;
	double altitude, speed, heading, satellites, km;
	memset(p, 0, sizeof(*p));
	if (first && !strncmp(line, "\xef\xbb\xbf", 3))
		line += 3;
	if (first && !strncmp(line, "日期 时间 经度 纬度", strlen("日期 时间 经度 纬度")))
		return 0;
	if (sscanf(line, " %lf , %lf %c", &p->lon, &p->lat, &extra) == 2) {
		p->utc = time(NULL);
	} else {
		if (sscanf(line, " %7[0-9] %7[0-9] %lf %lf %lf %lf %lf %lf %lf %c",
			   date, clock, &p->lon, &p->lat, &altitude, &speed, &heading,
			   &satellites, &km, &extra) != 9 || strlen(date) != 6 || strlen(clock) != 6 ||
		    !to_utc(date, clock, &p->utc) ||
		    !(altitude >= 0 && altitude <= 65535 && speed >= 0 && speed <= 6553.5 &&
		      heading >= 0 && heading <= 359 && heading == (int)heading &&
		      satellites >= 0 && satellites <= 255 && satellites == (int)satellites &&
		      km >= 0 && km <= 429496729.5))
			return -1;
		p->detailed = true;
		p->altitude = (uint16_t)(altitude + 0.5);
		p->speed = (uint16_t)(speed * 10 + 0.5);
		p->heading = (uint16_t)heading;
		p->satellites = (uint8_t)satellites;
		p->mileage = (uint32_t)(km * 10 + 0.5);
	}
	return p->lon >= -180 && p->lon <= 180 && p->lat >= -90 && p->lat <= 90 ? 1 : -1;
}
