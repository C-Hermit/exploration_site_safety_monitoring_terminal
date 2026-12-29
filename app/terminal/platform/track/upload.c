/* 独立线程读取轨迹。上传失败不影响控制台、实时报警或设备控制。 */
#include "platform/track/track.h"
#include "platform/network.h"
#include "platform/lab.h"
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

/* queue_path：向轨迹上传线程提交一个文件任务。 */
void queue_path(struct terminal *t, const char *name)
{
	char file[PATH_MAX];
	bool busy;
	if (!t->platform.enabled) {
		log_error("轨迹", "平台未启用，无法上传。检查平台地址、端口、终端身份并执行 apply");
		return;
	}
	if (!name) {
		if (!program_file(file, "path.txt")) {
			log_error("轨迹", "无法定位默认路径文件，请指定文件名");
			return;
		}
		name = file;
	}
	if (strlen(name) >= sizeof(t->upload.path)) {
		log_error("轨迹", "文件名过长，最多 %zu 字节", sizeof(t->upload.path) - 1);
		return;
	}
	pthread_mutex_lock(&t->lock);
	busy = t->upload.path[0] != '\0';
	if (!busy)
		strcpy(t->upload.path, name);
	pthread_mutex_unlock(&t->lock);
	if (busy)
		log_warn("轨迹", "已有上传任务，请等当前文件传输结束");
	else
		log_info("轨迹", "已提交上传任务，等待服务器确认");
}

/* 复用平台连接，一次提交一批并等待匹配的应答。 */
static bool send_batch(struct terminal *t, const struct position *points, unsigned int count,
		       unsigned int batch)
{
	bool ok, timeout, stopped, held;
	int64_t deadline = now_ms() + 20000;
	pthread_mutex_lock(&t->lock);
	memcpy(t->upload.points, points, count * sizeof(*points));
	t->upload.count = count;
	t->upload.ticket++;
	t->upload.state = BATCH_WAITING;
	while (!t->stop && t->upload.state == BATCH_WAITING && now_ms() < deadline) {
		pthread_mutex_unlock(&t->lock);
		usleep(10000);
		pthread_mutex_lock(&t->lock);
	}
	ok = t->upload.state == BATCH_OK;
	timeout = t->upload.state == BATCH_WAITING;
	stopped = t->stop;
	held = timeout && hold_history(&t->data);
	t->upload.state = BATCH_IDLE;
	pthread_mutex_unlock(&t->lock);
	if (ok)
		log_info("轨迹", "第 %u 批已确认（%u 点）", batch, count);
	else
		log_fail("轨迹", stopped ? ECANCELED : timeout ? ETIMEDOUT : EPROTO,
			 "第 %u 批（%u 点）%s", batch, count,
			 stopped ? "因程序退出中断" : held ? "等待联动结束超过 20 秒，请在联动结束后重试" :
			 timeout ? "等待发送或确认超过 20 秒" : "发送或确认失败");
	return ok;
}

static bool upload(struct terminal *t, const char *path)
{
	struct stat st;
	int input = open(path, O_RDONLY | O_NONBLOCK);
	FILE *file;
	char line[256];
	struct position points[TRACK_BATCH_CAPACITY];
	unsigned int count = 0, row = 0, pending = 0, batches = 0;
	int fd = -1;
	bool v21 = t->platform.v21, ok = false;
	if (input < 0) {
		log_fail("轨迹", errno, "打开 %s 失败", path);
		return false;
	}
	if (fstat(input, &st)) {
		log_fail("轨迹", errno, "读取 %s 属性失败", path);
		close(input);
		return false;
	}
	if (!S_ISREG(st.st_mode) || !(file = fdopen(input, "r"))) {
		log_fail("轨迹", S_ISREG(st.st_mode) ? errno : 0, "无法读取普通坐标文件 %s", path);
		close(input);
		return false;
	}
	if (!v21) {
		fd = lab_begin_path(t);
		if (fd < 0) {
			log_fail("轨迹", errno, "建立 lab 上传连接失败");
			goto out;
		}
	}
	while (!stopping(t) && fgets(line, sizeof(line), file)) {
		struct position point;
		int result = parse_point(line, &point, ++row == 1);
		if ((!strchr(line, '\n') && !feof(file)) || result < 0) {
			log_error("轨迹", "坐标文件第 %u 行无效，%s，文件 %s", row,
				  !strchr(line, '\n') && !feof(file) ? "行过长" : "检查列数、日期及坐标范围", path);
			goto out;
		}
		if (!result)
			continue;
		if (v21) {
			points[pending++] = point;
			if (pending < TRACK_BATCH_CAPACITY)
				continue;
			if (!send_batch(t, points, pending, batches + 1))
				goto out;
			batches++;
			count += pending;
			pending = 0;
		} else {
			if (!lab_send_point(fd, &point)) {
				log_fail("轨迹", errno, "第 %u 行，第 %u 个点发送失败", row, count + 1);
				goto out;
			}
			count++;
		}
	}
	if (ferror(file)) {
		log_fail("轨迹", errno, "读取 %s 失败，已处理 %u 行", path, row);
		goto out;
	}
	if ((!count && !pending) || !feof(file) || stopping(t)) {
		log_warn("轨迹", "%s", stopping(t) ? "程序退出，上传中断" : "文件没有有效坐标点");
		goto out;
	}
	if (pending) {
		if (!send_batch(t, points, pending, batches + 1))
			goto out;
		batches++;
		count += pending;
	}
	/* V2.1 逐批确认，文本联调协议在文件结束后一次确认总数。 */
	ok = v21 || lab_end_path(fd, count);
	if (!ok)
		log_fail("轨迹", errno, "等待 lab 结束确认失败，期望确认 %u 点", count);
out:
	if (v21)
		log_info("轨迹", "已确认历史坐标 %u 个点（%u 批）", count, batches);
	if (fd >= 0) close(fd);
	fclose(file);
	return ok;
}

void *upload_worker(void *arg)
{
	struct terminal *t = arg;
	char path[PATH_MAX];
	while (!stopping(t)) {
		pthread_mutex_lock(&t->lock);
		strcpy(path, t->upload.path);
		pthread_mutex_unlock(&t->lock);
		if (path[0]) {
			bool ok = upload(t, path);
			pthread_mutex_lock(&t->lock);
			t->upload.path[0] = '\0';
			pthread_mutex_unlock(&t->lock);
			log_write(ok ? "INFO" : "ERROR", "轨迹", 0, "%s", ok ? "路径上传已确认" : "路径上传失败或未获确认");
		}
		usleep(100000);
	}
	return NULL;
}
