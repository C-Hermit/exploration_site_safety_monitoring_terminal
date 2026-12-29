#ifndef TERMINAL_H
#define TERMINAL_H

#include "core/snapshot.h"
#include "config/settings.h"
#include "core/log.h"
#include "platform/platform_config.h"
#include <limits.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdint.h>
#include <time.h>

/* 终端上下文持有配置、队列和线程间共享状态，单次采样的数据在 snapshot.h。 */
#define REPORT_CAPACITY 32
#define NAV_CAPACITY 64
enum gps_request { GPS_IDLE, GPS_STATUS, GPS_START, GPS_ENABLE, GPS_OUTPUT, GPS_NMEA };

struct report_queue {
	struct snapshot items[REPORT_CAPACITY];
	unsigned int head, count, dropped;
};

/* 切换平台或终端身份时整体清空，不保存坐标、完整身份或原帧。 */
#define REPORT_TEXT_SIZE 256
struct confirmed_reports {
	unsigned int dial_sources; /* 当前事件中已经平台确认且尚未解除的环境报警位 */
	char latest[REPORT_TEXT_SIZE];
	char active[REPORT_TEXT_SIZE]; /* 短报警解除后仍可核对最近一次开启状态 */
};

struct key_queue {
	char items[NAV_CAPACITY];
	unsigned int head, count;
};

/* 0x0704 的批头占 3 字节，每点最多含 2 字节长度和 37 字节定位体。 */
#define TRACK_BATCH_CAPACITY 26

/* 同时只接收一个 uppath。ticket 防止迟到应答被算到下一批。 */
struct upload_job {
	char path[PATH_MAX];         /* 空串表示没有任务 */
	struct position points[TRACK_BATCH_CAPACITY];
	unsigned int count, ticket;
	enum { BATCH_IDLE, BATCH_WAITING, BATCH_OK, BATCH_FAILED } state;
};

/* 控制台和平台只提交控制意图，监测线程独占执行器。 */
struct monitor_control {
	bool fan_on, fan_off, fan_available;
	int64_t fan_test_until;      /* 本机短时试转，报警和平台命令优先 */
	int64_t beep_test_until;     /* 本机短时试鸣，报警发生时立即转入联动 */
	bool remote_alarm, access_granted;
	bool temp_limits;
	int temp_min_mc, temp_max_mc;
	int remote_work;
	int64_t work_start;          /* 单调时钟毫秒 */
	unsigned int adc_watch;       /* 剩余观察轮次，由采样线程递减，不另开 ADC */
};

/* AT 请求由拨号线程串行处理，数据连接进程只由 4G 数据线程管理。 */
struct modem_state {
	bool local_gps;
	enum gps_request gps_request; /* AT 线程一次处理一条，避免与报警拨号抢占串口 */
	char phone[18];              /* 平台下发的报警号码，与终端 SIM 号分开 */
	char phone_error[192];       /* 最近一次 0x8813 失败原因，不含号码，收到有效指令后清空 */
	bool data_wanted, data_status;
	char data_apn[64];
};

struct terminal {
	bool demo;
	struct settings draft;       /* 仅串口主线程编辑，apply 后才对工作线程可见 */
	struct platform_config link; /* 平台线程独占的当前会话副本 */

	/* lock 保护共享状态；monitor、gps、call、indicator、platform 分别拥有自己的 snapshot 字段。 */
	pthread_mutex_t lock;
	bool stop;
	bool protocol_trace;           /* 临时 V2.1 RX/TX 十六进制跟踪开关 */
	struct settings settings;
	unsigned int version;

	struct snapshot data;
	struct monitor_control control;
	struct modem_state modem;
	struct key_queue keys;
	int simulated[SENSOR_COUNT];
	unsigned int simulated_enabled;

	struct platform_config platform;
	char network_status[160];    /* 最近一次连接或应答结果，由平台线程维护 */
	struct report_queue reports;
	struct confirmed_reports confirmed;
	struct upload_job upload;
};

/* runtime.c：程序路径、时钟和带锁的状态读取。 */
/* 根据可执行文件位置拼接运行时文件路径。 */
bool program_file(char *path, const char *name);
/* 返回不受系统校时影响的单调毫秒时间。 */
int64_t now_ms(void);
/* 在线程安全地读取程序停止标志。 */
bool stopping(struct terminal *t);
/* 在线程安全地复制当前状态快照。 */
struct snapshot snapshot(struct terminal *t);

/* 下列三个操作构成一次排队、取样、确认流程，调用者持有 lock。 */
/* 将状态变化加入有界平台上报队列，满时淘汰最早记录。 */
void queue_report(struct terminal *t);
/* 读取上报队列队首但不出队。 */
bool peek_report(const struct report_queue *q, struct snapshot *s, unsigned int *dropped);
/* 在平台确认后移除仍对应当前溢出计数的队首记录。 */
void acknowledge_report(struct report_queue *q, unsigned int dropped);

#endif
