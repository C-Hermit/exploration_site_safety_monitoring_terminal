#include <hal/adc.h>
#include <uapi/adc_ioctl.h>
#include <fcntl.h>
#include <sys/ioctl.h>
#include "device_read.h"

/* 逻辑传感器名与板上 ADC 引脚的唯一映射表，返回 -1 表示该板未接出。 */
int adc_channel(enum adc_sensor sensor)
{
	switch (sensor) {
	case ADC_POTENTIOMETER: return 0;
	case ADC_SMOKE:         return 5;
#if defined(CONFIG_FS6818M4)
	case ADC_ALCOHOL:       return 7;
	case ADC_LIGHT:         return 6; /* M4 的 AD2 光强独占 ADC6，AD3 保持断开。 */
#elif defined(CONFIG_FS6818B)
	case ADC_LIGHT:         return 1;
#else
#error Unsupported ADC board
#endif
	default:                return -1;
	}
}

bool adc_supported(enum adc_sensor sensor)
{
	int channel = adc_channel(sensor);
	return channel >= 0 && channel <= 7;
}

int adc_select(int fd, enum adc_sensor sensor)
{
	int channel = adc_channel(sensor);

	if (channel < 0 || channel > 7) {
		errno = EINVAL;
		return -1;
	}
	return ioctl(fd, ADC_SET_CHANNEL, (unsigned long)channel);
}

int adc_open(enum adc_sensor sensor)
{
	int fd = open("/dev/adc", O_RDWR);

	if (fd >= 0 && adc_select(fd, sensor) < 0) {
		int error = errno;
		close(fd);
		errno = error;
		return -1;
	}
	return fd;
}

int adc_read_voltage(int fd, double *volts)
{
	int raw;

	if (!volts) {
		errno = EINVAL;
		return -1;
	}
	if (device_read_record(fd, &raw, sizeof(raw)) < 0)
		return -1;
	/* 驱动接口约定每次返回一个 12 位原始码。拒绝越界数据，不做截断。 */
	if (raw < 0 || raw > 4095) {
		errno = ERANGE;
		return -1;
	}
	/* 12 位原始码按板卡 1.8 V 参考电压换算，采样层再转换为毫伏。 */
	*volts = 1.8 * raw / 4096;
	return 0;
}
