/* 命令解析只在主线程执行。耗时的文件上传和硬件操作交给相应的工作线程。 */
#include "ui/ui.h"
#include "modem/data.h"
#include "monitor/inputs.h"
#include "modem/gps.h"
#include "monitor/monitor.h"
#include "platform/track/track.h"
#include <stdio.h>
#include <string.h>
#include <signal.h>

/* console：读取串口控制台输入并分发命令。 */
void console(struct terminal *t, volatile sig_atomic_t *interrupted)
{
	char line[PATH_MAX + 32];
	print_help(t->demo);
	while (!*interrupted && fgets(line, sizeof(line), stdin)) {
		if (!strchr(line, '\n') && !feof(stdin)) {
			int c;
			while ((c = getchar()) != '\n' && c != EOF) {}
			log_error("命令", "命令超过 %zu 字节，已整行丢弃", sizeof(line) - 2);
		} else if (!execute_command(t, line)) {
			break;
		}
	}
}

void print_help(bool demo)
{
	flockfile(stdout);
	puts("? / ？ / help        显示帮助\n"
	     "info                 查看传感器和执行器状态\n"
	     "uppath [坐标文件]    分批上传九列轨迹或经度,纬度，默认程序目录下 path.txt\n"

	     "prev / next          数码管前翻 / 后翻（键盘 * / #）\n"
	     "net status           查看网卡、平台路由和连接状态\n"
	     "net start [APN]      启动随包 4G 数据连接，默认沿用 SIM 配置\n"
	     "net stop             关闭本程序启动的 4G 数据连接\n"
	     "gps status / start   查询移远 GNSS 和输出设置 / 按需启动定位\n"
	     "date -u              查看系统 UTC\n"
	     "date -u -s \"YYYY-MM-DD HH:MM:SS\"  用给定的 UTC 校准板端时钟\n"
	     "diagnostic           查看维护诊断命令\n"
	     "quit                 退出");
	settings_help();
	if (demo)
		puts("sample <名称> <值>   模拟输入：light/alcohol/gas 用 mV，ch4/h2s 用 0 或 1，temp 用毫摄氏度\n"
		     "                     值为 err 模拟读数失败");
	funlockfile(stdout);
}

static void navigate(struct terminal *t, char key)
{
	bool full;
	pthread_mutex_lock(&t->lock);
	full = t->keys.count == NAV_CAPACITY;
	if (!full) {
		t->keys.items[(t->keys.head + t->keys.count) % NAV_CAPACITY] = key;
		t->keys.count++;
	}
	pthread_mutex_unlock(&t->lock);
	if (full)
		log_warn("键盘", "翻页队列已满，本次翻页未提交");
}

/* 无参数时从可执行文件旁读取默认路线，允许从任意工作目录启动。 */
static void show_status(struct terminal *t)
{
	struct snapshot s;
	struct confirmed_reports confirmed;
	char phone[sizeof(t->modem.phone)], network[sizeof(t->network_status)];
	char phone_error[sizeof(t->modem.phone_error)];
	unsigned int pending, dropped;

	pthread_mutex_lock(&t->lock);
	s = t->data;
	confirmed = t->confirmed;
	strcpy(phone, t->modem.phone);
	strcpy(phone_error, t->modem.phone_error);
	strcpy(network, t->network_status);
	pending = t->reports.count;
	dropped = t->reports.dropped;
	pthread_mutex_unlock(&t->lock);

	flockfile(stdout);
	print_info(&s);
	if (*network)
		printf("平台 %s\n", network);
	if (s.vehicle.valid)
		printf("车辆 ACC=%d 继电器=%d 里程=%u.%u km 信号=%d 卫星=%d 高程=%d m\n",
		       s.vehicle.acc, s.vehicle.relay, s.vehicle.mileage / 10, s.vehicle.mileage % 10,
		       s.vehicle.signal, s.vehicle.satellites, s.vehicle.altitude);
	if (confirmed.latest[0])
		printf("最新已确认 0x0200 %s\n", confirmed.latest);
	if (confirmed.active[0] && strcmp(confirmed.active, confirmed.latest))
		printf("最近开启记录（已确认） 0x0200 %s\n", confirmed.active);
	if (s.gps_reason)
		printf("GPS %s\n", s.gps_reason);
	if (t->platform.enabled && t->platform.v21 && (s.alarm_mask & DIAL_ALARMS))
		printf("事件 #%u 环境报警 0x0200 %s\n", s.incident,
		       (confirmed.dial_sources & s.alarm_mask) ? "已获平台确认" : "等待匹配的 0x8001");
	if (*phone_error)
		printf("上次号码指令未生效，%s\n", phone_error);
	if (!phone[0] && *phone_error)
		puts("当前无有效报警号码，请在平台重新下发 0x8813");
	else if (!phone[0])
		puts(t->platform.v21 ? "报警号码未下发，请在平台下发 0x8813" : "报警号码未下发");
	else if (strlen(phone) > 4)
		printf("已接收报警号码，尾号 %s\n", phone + strlen(phone) - 4);
	else
		puts("已接收报警号码");
	if (!t->demo) {
		const char *allowed = setting(&t->settings, ALLOWED_PHONE);
		if (!allowed)
			puts("拨号未配置 ALLOWED_PHONE");
		else if (*phone && strcmp(allowed, phone))
			puts("拨号被阻止，平台号码与 ALLOWED_PHONE 不一致");
		else if (*phone)
			puts("平台号码与 ALLOWED_PHONE 一致，使用固定 AT 设备");
	}
	if (pending || dropped)
		printf("待上报 %u 条，队列溢出丢弃 %u 条\n", pending, dropped);
	funlockfile(stdout);
}

/* 联调入口与日常命令分开，避免在常用列表里堆叠诊断子命令。 */
static void diagnostic_command(struct terminal *t, const char *action, const char *extra)
{
	if (extra) {
		log_error("命令", "用法 diagnostic [adc|fan|beep|trace]");
	} else if (!action) {
		puts("diagnostic adc    观察 50 轮 ADC 原值和滤波值（mV）\n"
		     "diagnostic fan    无报警时试转风扇\n"
		     "diagnostic beep   无报警时试鸣蜂鸣器\n"
		     "diagnostic trace  开关 V2.1 原始报文的临时 HEX 记录");
	} else if (!strcmp(action, "adc")) {
		pthread_mutex_lock(&t->lock);
		t->control.adc_watch = 50;
		pthread_mutex_unlock(&t->lock);
	} else if (!strcmp(action, "fan")) {
		request_fan_test(t);
	} else if (!strcmp(action, "beep")) {
		request_beep_test(t);
	} else if (!strcmp(action, "trace")) {
		bool enabled;
		pthread_mutex_lock(&t->lock);
		enabled = t->protocol_trace = !t->protocol_trace;
		pthread_mutex_unlock(&t->lock);
		log_warn("协议", "V2.1 HEX 调试%s；日志含终端身份、号码和坐标，复现后关闭",
			 enabled ? "已开启" : "已关闭");
	} else {
		log_error("命令", "未知诊断项目，请输入 diagnostic");
	}
}

static const char whitespace[] = " \t\r\n";

/* 保留路径中间的空格，串口输入允许 CRLF。 */
static char *trim_argument(char *rest)
{
	char *end;

	if (!rest)
		return NULL;
	rest += strspn(rest, whitespace);
	end = rest + strlen(rest);
	while (end > rest && strchr(whitespace, end[-1]))
		*--end = '\0';
	return *rest ? rest : NULL;
}

/* 修改传入的行缓冲区。只有合法的 quit 命令才返回 false。 */
bool execute_command(struct terminal *t, char *line)
{
	char *save, *param, *extra;
	char *cmd = strtok_r(line, whitespace, &save);

	if (!cmd)
		return true;
	save = trim_argument(save);
	if (settings_command(t, cmd, save))
		return true;
	if (!strcmp(cmd, "uppath")) {
		queue_path(t, save);
		return true;
	}
	if (!strcmp(cmd, "date")) {
		clock_command(t->demo, save);
		return true;
	}

	param = save ? strtok_r(save, whitespace, &save) : NULL;
	extra = param ? strtok_r(NULL, whitespace, &save) : NULL;
	if (!strcmp(cmd, "net")) {
		if (extra && strtok_r(NULL, whitespace, &save))
			log_error("网络", "用法 net status、net start [APN]、net stop");
		else
			data_command(t, param, extra);
	} else if (!strcmp(cmd, "diagnostic")) {
		diagnostic_command(t, param, extra);
	} else if (!strcmp(cmd, "gps")) {
		if (extra || !param || (strcmp(param, "status") && strcmp(param, "start")))
			log_error("命令", "用法 gps status 或 gps start");
		else
			request_gps(t, param);
	} else if (t->demo && !strcmp(cmd, "sample")) {
		if (!extra || strtok_r(NULL, whitespace, &save) || !simulate_sample(t, param, extra))
			log_error("命令", "用法 sample <名称> <值>，模拟量 0~1800 mV，触点 0 或 1，缺测用 err");
	} else if (param) {
		log_error("命令", "参数错误，请输入 help 核对格式");
	} else if (!strcmp(cmd, "help") || !strcmp(cmd, "?") || !strcmp(cmd, "？")) {
		print_help(t->demo);
	} else if (!strcmp(cmd, "info")) {
		show_status(t);
	} else if (!strcmp(cmd, "prev") || !strcmp(cmd, "next")) {
		navigate(t, !strcmp(cmd, "prev") ? '*' : '#');
	} else if (!strcmp(cmd, "quit")) {
		return false;
	} else {
		log_error("命令", "未知命令，请输入 help");
	}
	return true;
}
