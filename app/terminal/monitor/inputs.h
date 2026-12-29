#ifndef TERMINAL_INPUTS_H
#define TERMINAL_INPUTS_H

#include "core/terminal.h"

struct adc_history {
	int older, previous;
	bool initialized;
};

struct inputs {
	int alcohol_first_mv;     /* 实物 ADC7 切换后的首次转换，供 diagnostic adc 对照 */
	int adc_error;            /* 打开 /dev/adc 失败时保存的 errno */
	struct adc_history history[ADC_COUNT]; /* 每路独立，只由采样线程更新 */
	int alcohol_clear_count;  /* 连续达到解除条件的有效样本数，重新应用配置时清零 */
	int low[SENSOR_COUNT], high[SENSOR_COUNT];
	const char *path[SENSOR_COUNT];
	unsigned int enabled;     /* 已启用，参与采集或显示 */
	unsigned int configured;  /* 有可用的报警判据 */
	unsigned int usable;      /* 实物输入存在且没有通道冲突 */
};

/* 返回传感器的显示名称。 */
const char *sensor_name(int index);
/* 返回传感器对应的配置项名称。 */
const char *input_setting(int i);
/* 描述传感器当前读数的来源。 */
void input_origin(const struct inputs *in, int i, bool demo, char *text, size_t size);
/* 记录输入故障、报警和恢复变化。 */
void report_inputs(const struct inputs *in, const struct snapshot *old,
		   const struct snapshot *s, bool demo);
/* 输出 ADC 观察窗口中的原始值和显示值。 */
void observe_adc(const struct inputs *in, const struct snapshot *s, bool demo, unsigned int left);
/* 打印当前输入状态和诊断信息。 */
void print_input_status(const struct snapshot *s);

/* 更新模拟模式中的一项传感器读数。 */
bool simulate_sample(struct terminal *t, const char *name, const char *text);
/* 根据配置初始化输入来源和阈值。 */
void inputs_init(struct inputs *inputs, const struct settings *config, bool demo);
/* 打开采样所需的 ADC 设备。 */
int inputs_open(struct inputs *inputs);
/* 关闭采样使用的 ADC 文件描述符。 */
void inputs_close(int fd);
/* 采集一轮输入并交给报警规则处理。 */
void sample_inputs(struct terminal *t, struct inputs *inputs, int adc,
		   struct snapshot *sample);


#endif
