#include "core/terminal.h"
#include "core/drivers.h"
#include "modem/call.h"
#include "modem/data.h"
#include "modem/gps.h"
#include "monitor/monitor.h"
#include "platform/platform.h"
#include "platform/v21/v21.h"
#include "platform/lab.h"
#include "platform/track/track.h"
#include "ui/ui.h"
#include <signal.h>
#include <stdio.h>
#include <string.h>

static volatile sig_atomic_t interrupted;

/* on_signal：记录主线程收到的退出信号。 */
static void on_signal(int sig)
{
	(void)sig;
	interrupted = 1;
}


/* main：执行本程序或测试程序的入口流程。 */
int main(int argc, char **argv)
{
	static const struct {
		const char *name;
		void *(*start)(void *);
	} workers[] = {
		{ "指示灯", indicator_worker },
		{ "监测", monitor_worker },
		{ "数码管", panel_worker },
		{ "平台", platform_worker },
		{ "轨迹", upload_worker },
		{ "拨号", call_worker },
		{ "GPS", gps_worker },
		{ "4G数据", data_worker }
	};
	/* 所有工作线程共享的终端上下文；未显式列出的字段由 C 自动清零。 */
	struct terminal t = {
		.lock = PTHREAD_MUTEX_INITIALIZER, /* 保护线程间共享状态。 */
		/* 模拟模式下三路 ADC 的默认值，单位为 mV。 */
		.simulated = { [LIGHT] = 900, [ALCOHOL] = 410, [GAS] = 500 },
		.simulated_enabled = ADC_MASK, /* 模拟模式默认启用三路 ADC。 */
		/* -1 表示设备状态尚未由对应工作线程确认。 */
		.data = { .enabled = ADC_MASK, .beep = -1, .fan = -1, .gps = -1 }
	};
	pthread_t threads[sizeof(workers) / sizeof(workers[0])];
	struct sigaction action = { .sa_handler = on_signal };
	sigset_t signals;
	size_t started = 0, i;
	int error = 0;

	if (argc > 2 || (argc == 2 && strcmp(argv[1], "--demo"))) {
		fprintf(stderr, "Usage: %s [--demo]\n", argv[0]);
		return 1;
	}
	t.demo = argc == 2;
	setvbuf(stdout, NULL, _IOLBF, 0);
	log_info("启动", "%s", t.demo ? "模拟模式：不访问板载设备，不拨号" : "FS6818 监控终端（实验程序）");
	/* 设备线程首次打开节点前完成驱动加载和枚举。 */
	if (!t.demo)
		prepare_drivers();
	load_settings(&t);
	t.control.work_start = now_ms();
	for (i = 0; i < SENSOR_COUNT; ++i)
		t.data.reading[i] = NO_READING;

	/* 子线程继承信号屏蔽字。创建完毕后只有主线程接收退出信号，打断 fgets。 */
	sigemptyset(&signals);
	sigaddset(&signals, SIGINT);
	sigaddset(&signals, SIGTERM);
	pthread_sigmask(SIG_BLOCK, &signals, NULL);
	sigemptyset(&action.sa_mask);
	sigaction(SIGINT, &action, NULL);
	sigaction(SIGTERM, &action, NULL);
	for (; started < sizeof(threads) / sizeof(threads[0]); started++) {
		error = pthread_create(&threads[started], NULL, workers[started].start, &t);
		if (error) {
			log_fail("启动", error, "创建%s线程失败", workers[started].name);
			break;
		}
	}
	pthread_sigmask(SIG_UNBLOCK, &signals, NULL);
	if (!error)
		console(&t, &interrupted);

	/* 启动失败时也只回收实际创建成功的线程。 */
	pthread_mutex_lock(&t.lock);
	t.stop = true;
	pthread_mutex_unlock(&t.lock);
	while (started)
		pthread_join(threads[--started], NULL);
	pthread_mutex_destroy(&t.lock);
	log_info("退出", "已回收工作线程");
	return error != 0;
}
