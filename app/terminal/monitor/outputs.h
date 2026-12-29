#ifndef TERMINAL_OUTPUTS_H
#define TERMINAL_OUTPUTS_H

#include "core/terminal.h"

/* 仅由监测线程持有。配置改变时保留已经打开的设备。 */
struct outputs {
	int motor, buzzer;
	char device[SETTING_SIZE];
	int rate;           /* 配置的 DAC 给定值 */
	int applied_rate;   /* 上次成功下发的值，-1 表示设备状态未知 */
	int beep_error, fan_error;
	int beep_hz;
};

/* 打开蜂鸣器设备并初始化执行器状态。 */
bool outputs_open(struct outputs *out, bool demo);
/* 停止并关闭蜂鸣器和风扇设备。 */
void outputs_close(struct outputs *out);
/* 应用蜂鸣器频率配置但不改变开关状态。 */
void configure_beep(struct outputs *out, const struct settings *config, bool demo);
/* 按配置打开或切换风扇设备。 */
void configure_fan(struct outputs *out, const struct settings *config);
/* 将联动目标下发到蜂鸣器和风扇。 */
void drive_outputs(struct outputs *out, struct snapshot *s, bool run_fan);
#endif
