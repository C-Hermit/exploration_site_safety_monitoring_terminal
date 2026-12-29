#ifndef TERMINAL_UI_H
#define TERMINAL_UI_H

#include "core/terminal.h"
#include <signal.h>

/* 数码管五页依次显示光强、酒精、气体/烟雾、经度和纬度。 */
enum page { LONGITUDE_PAGE = ADC_COUNT, LATITUDE_PAGE, PAGE_COUNT };

#define PANEL_DEFAULT 0

struct panel {
	int page;
	int64_t manual_until, advance;
};

/* 运行 LED 状态指示工作线程。 */
void *indicator_worker(void *arg);
/* 运行键盘读取和数码管显示工作线程。 */
void *panel_worker(void *arg);
/* 读取串口控制台输入并分发命令。 */
void console(struct terminal *t, volatile sig_atomic_t *interrupted);
/* 输出终端控制台帮助信息。 */
void print_help(bool demo);
/* 查看 UTC，或在实物模式下按操作员给出的 UTC 校时。 */
void clock_command(bool demo, char *args);
/* 解析并执行一条控制台命令。 */
bool execute_command(struct terminal *t, char *line);
/* 打印快照的详细状态信息。 */
void print_info(const struct snapshot *s);
/* 根据快照选择 LED 运行模式。 */
enum mode select_mode(const struct snapshot *s, int64_t uptime);
/* 计算 LED 模式在当前时间的颜色。 */
int active_color(enum mode mode, int64_t elapsed);
/* 根据按键和时间推进数码管页面。 */
void panel_step(struct panel *panel, int key, int64_t now);
/* 返回数码管页面对应的显示值。 */
int panel_value(const struct snapshot *s, int page);
/* 将页面数值格式化为数码管字符帧。 */
int panel_format(char digits[9], int page, int value);
#endif
