#include "core/snapshot.h"
#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

/* 单行顺序为 ACC、继电器、GPS、北斗、里程、信号、卫星数、高程。
 * 不允许文本文件覆盖风扇、定位有效位、报警位或设备身份。 */
bool read_vehicle(const char *path, struct vehicle_data *vehicle)
{
	static const unsigned long limits[] = {1, 1, 1, 1, UINT32_MAX, 255, 255, 65535};
	unsigned long fields[8];
	char buf[128], *p = buf, *end;
	struct stat st;
	ssize_t n;
	int i, fd;

	*vehicle = (struct vehicle_data){0};
	if (!path)
		return false;
	fd = open(path, O_RDONLY | O_NONBLOCK | O_NOCTTY);
	if (fd < 0)
		return false;
	n = fstat(fd, &st) == 0 && S_ISREG(st.st_mode) ? read(fd, buf, sizeof(buf)) : -1;
	close(fd);
	if (n <= 0 || n >= (ssize_t)sizeof(buf) || n != st.st_size || memchr(buf, 0, n))
		return false;
	buf[n] = 0;
	for (i = 0; i < 8; ++i) {
		p += strspn(p, " \t");
		if (*p < '0' || *p > '9')
			return false;
		errno = 0;
		fields[i] = strtoul(p, &end, 10);
		if (errno || fields[i] > limits[i])
			return false;
		p = end;
	}
	if (p[strspn(p, " \t\r\n")])
		return false;
	*vehicle = (struct vehicle_data){
		.valid = true, .acc = fields[0], .relay = fields[1],
		.gps_used = fields[2], .bds_used = fields[3], .mileage = fields[4],
		.signal = fields[5], .satellites = fields[6], .altitude = fields[7]
	};
	return true;
}
