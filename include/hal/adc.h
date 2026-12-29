#ifndef HAL_ADC_H
#define HAL_ADC_H

#include <stdbool.h>

enum adc_sensor {
	ADC_ALCOHOL,
	ADC_LIGHT,
	ADC_SMOKE,
	ADC_POTENTIOMETER
};

/* 返回传感器对应的板载 ADC 通道。 */
int adc_channel(enum adc_sensor sensor);
/* 判断板型是否支持指定 ADC 传感器。 */
bool adc_supported(enum adc_sensor sensor);
/* 打开 ADC 设备并选择初始通道。 */
int adc_open(enum adc_sensor sensor);
/* 切换 ADC 设备当前采样通道。 */
int adc_select(int fd, enum adc_sensor sensor);
/* 读取一次 ADC 转换并换算为电压。 */
int adc_read_voltage(int fd, double *volts);

#endif
