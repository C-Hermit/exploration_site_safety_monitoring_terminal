#ifndef TERMINAL_ALARM_H
#define TERMINAL_ALARM_H

#include "core/snapshot.h"

/* 酒精越线即报警，恢复时需要回差和连续有效样本。 */
#define ALCOHOL_HYST_MV 10
#define ALCOHOL_CLEAR_SAMPLES 3

/* 根据报警方向计算酒精报警解除边界。 */
int alcohol_clear_mv(const struct input_status *status);
/* 根据采样快照更新各传感器报警位。 */
void evaluate_alarms(struct snapshot *sample, int *alcohol_clear_count);
/* 判断当前报警是否要求风扇联动。 */
bool fan_required(unsigned int previous, unsigned int current, bool suppressed);
/* 判断报警变化是否产生新的事件编号。 */
bool starts_incident(unsigned int previous, unsigned int current, bool suppressed);

#endif
