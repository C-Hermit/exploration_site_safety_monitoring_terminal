#ifndef TERMINAL_SNAPSHOT_H
#define TERMINAL_SNAPSHOT_H

#include <limits.h>
#include <stdbool.h>
#include <stdint.h>
#include <time.h>

/* 前三位对应 ADC 通道，枚举值也用作本机 enabled 和 alarm_mask 的位号。 */
enum sensor {
	LIGHT, ALCOHOL, GAS, ADC_COUNT,
	METHANE = ADC_COUNT, SULFIDE, TEMPERATURE, WORK_TIME, SENSOR_COUNT
};

enum mode { STARTING, NORMAL, ALARM, DEGRADED };
enum dial_state { DIAL_IDLE, DIAL_PENDING, DIAL_SUBMITTED, DIAL_FAILED, DIAL_SIMULATED };

#define BIT_OF(i) (1u << (i))
#define ADC_MASK (BIT_OF(ADC_COUNT) - 1)
/* 仅这些环境报警参与电话联动，温度与作业状态单独处理。 */
#define DIAL_ALARMS (ADC_MASK | BIT_OF(METHANE) | BIT_OF(SULFIDE))
#define REMOTE_WORK BIT_OF(SENSOR_COUNT)
#define NO_READING INT_MIN
#define FAN_ALARMS (DIAL_ALARMS | BIT_OF(TEMPERATURE))

/* 与当前采样同时发布，避免命令行把新配置误当成旧读数的判断条件。 */
struct input_status {
	int low, high;           /* 触发边界，未设置的方向为 INT_MIN / INT_MAX */
	bool configured;
	const char *problem;     /* 指向固定的错误描述，正常时为 NULL */
	int error;
};

/* 经纬度用带符号的度。高程、速度、方向、里程分别用 m、0.1 km/h、度、0.1 km。 */
struct position {
	double lon, lat;
	time_t utc;
	uint16_t altitude, speed, heading;
	uint8_t satellites;
	uint32_t mileage;
	bool detailed;
};

/* 可选车辆采集文件。整体校验通过后才发布。 */
struct vehicle_data {
	bool valid, acc, relay, gps_used, bds_used;
	uint32_t mileage;       /* 0.1 km */
	uint8_t signal, satellites;
	uint16_t altitude;      /* m */
};

/* 共享快照按字段分区：monitor 写采样/报警/执行器/车辆，gps 写定位，call 写 dial，indicator 写 led，platform 写 online/确认状态。跨线程访问须持有 terminal.lock，新字段只设一个写入者。 */
struct snapshot {
	struct vehicle_data vehicle;
	int reading[SENSOR_COUNT];   /* 显示值：滤波后的毫伏、数字触点、毫摄氏度或作业秒数 */
	int raw_mv[ADC_COUNT];       /* 本轮模拟量原值，保留越界瞬间的触发依据 */
	struct input_status input[SENSOR_COUNT];
	bool remote_alarm, access_granted;
	unsigned int enabled;        /* 已启用的传感器 */
	unsigned int alarm_mask;     /* 本机报警源，protocol.c 负责转换为平台位号 */
	unsigned int incident;       /* 新事件递增，同一事件只尝试一次拨号 */
	int beep, fan, gps;          /* -1 未知，0 关闭或失锁，1 开启或定位 */
	bool beep_testing;
	bool online, ready, fault;
	int led;                     /* enum mode，-1 表示设备不可用 */
	enum dial_state dial;
	struct position position;
	int work_status;
	bool gps_fault;
	const char *gps_reason;
};

/* 样品箱报警只请求蜂鸣器，不代表门磁反馈，不改变现场传感器报警。 */
static inline bool alarm_active(const struct snapshot *s)
{
	return s->alarm_mask || s->remote_alarm;
}

/* 试鸣只在本地显示，不能在平台制造蜂鸣器报警。保留设备错误和真实报警。 */
static inline int report_beep(const struct snapshot *s)
{
	return s->beep_testing && !alarm_active(s) && s->beep == 1 ? 0 : s->beep;
}

/* 环境报警的闪光位表示报警灯效请求，不等待指示灯线程就绪；
 * 其他报警保持原有规则，仅在指示灯可用时上报闪光。 */
static inline bool report_flash(const struct snapshot *s)
{
	return (s->alarm_mask & DIAL_ALARMS) || (s->alarm_mask && s->led >= 0);
}

/* 现场联动期间将 V2.1 上报窗口留给实时报警和状态。 */
static inline bool hold_history(const struct snapshot *s)
{
	return alarm_active(s) || s->fan == 1 || report_beep(s) == 1;
}

#endif
