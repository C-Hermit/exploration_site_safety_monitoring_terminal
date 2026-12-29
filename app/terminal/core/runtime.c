#include "core/terminal.h"
#include <string.h>
#include <time.h>
#include <unistd.h>

/* 默认路径与配置均以可执行文件所在目录为准，不受启动目录影响。 */
bool program_file(char *path, const char *name)
{
	char *base;
	ssize_t n = readlink("/proc/self/exe", path, PATH_MAX - 1);
	if (n < 0 || n >= PATH_MAX - 1)
		return false;
	path[n] = '\0';
	base = strrchr(path, '/');
	if (!base || (size_t)(base + 1 - path) + strlen(name) >= PATH_MAX)
		return false;
	strcpy(base + 1, name);
	return true;
}


/* 用于超时、轮显和灯效。系统校时不会改变已过去的时间。 */
int64_t now_ms(void)
{
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

/* stopping：在线程安全地读取程序停止标志。 */
bool stopping(struct terminal *t)
{
	bool stop;
	pthread_mutex_lock(&t->lock);
	stop = t->stop;
	pthread_mutex_unlock(&t->lock);
	return stop;
}

/* snapshot：在线程安全地复制当前状态快照。 */
struct snapshot snapshot(struct terminal *t)
{
	struct snapshot value;
	pthread_mutex_lock(&t->lock);
	value = t->data;
	pthread_mutex_unlock(&t->lock);
	return value;
}

/* 慢网络不能阻塞本地报警。队满时淘汰最早的变化，info 会显示丢弃计数。 */
void queue_report(struct terminal *t)
{
	struct report_queue *q = &t->reports;

	if (q->count == REPORT_CAPACITY) {
		q->head = (q->head + 1) % REPORT_CAPACITY;
		q->count--;
		q->dropped++;
	}
	q->items[(q->head + q->count) % REPORT_CAPACITY] = t->data;
	q->count++;
}

bool peek_report(const struct report_queue *q, struct snapshot *s, unsigned int *dropped)
{
	if (!q->count)
		return false;
	*s = q->items[q->head];
	*dropped = q->dropped;
	return true;
}

/* 只有平台线程出队。等待应答期间若发生溢出，原队首已被淘汰，保留新的队首。 */
void acknowledge_report(struct report_queue *q, unsigned int dropped)
{
	if (q->count && dropped == q->dropped) {
		q->head = (q->head + 1) % REPORT_CAPACITY;
		q->count--;
	}
}
