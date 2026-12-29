#ifndef HAL_DEVICE_READ_H
#define HAL_DEVICE_READ_H

#include <errno.h>
#include <unistd.h>

/* 每次 read 对应一次采样，短读不能和下一条记录拼接。 */
static inline int device_read_record(int fd, void *record, size_t size)
{
	ssize_t n;

	do {
		n = read(fd, record, size);
	} while (n < 0 && errno == EINTR);
	if (n < 0)
		return -1;
	if ((size_t)n != size) {
		errno = EIO;
		return -1;
	}
	return 0;
}

#endif
