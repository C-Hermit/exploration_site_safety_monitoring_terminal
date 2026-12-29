/* 仅在用户通过串口要求时启动数据拨号。即使拨号失败，平台线程照常重试，
 * 本地监测和语音拨号也独立运行。程序退出时只回收自己创建的进程。
 */
#include "modem/data.h"
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <net/if.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

/* valid_apn：校验 APN 的字符和长度限制。 */
bool valid_apn(const char *name)
{
	size_t n = strlen(name);
	return n > 0 && n < 64 && name[0] != '-' && name[0] != '.' &&
	       name[n-1] != '.' && !strstr(name, "..") &&
	       strspn(name, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789.-") == n;
}

/* data_command：提交 4G 数据连接的启动、停止或查询请求。 */
void data_command(struct terminal *t, const char *action, const char *apn)
{
	const char *reason = NULL;
	if (!action || (strcmp(action, "start") && (apn ||
	    (strcmp(action, "stop") && strcmp(action, "status"))))) {
		log_error("网络", "用法 net status、net start [APN]、net stop");
		return;
	}
	if (apn && !valid_apn(apn)) {
		log_error("网络", "APN 只能使用 1~63 个英文字母、数字、点和连字符");
		return;
	}
	if (t->demo) {
		log_info("网络", "模拟模式不操作网络设备");
		return;
	}
	pthread_mutex_lock(&t->lock);
	if (!strcmp(action, "status")) {
		t->modem.data_status = true;
	} else if (!strcmp(action, "start")) {
		if (t->modem.data_wanted)
			reason = "已请求联网，换 APN 请先执行 net stop";
		else {
			t->modem.data_wanted = true;
			strcpy(t->modem.data_apn, apn ? apn : "");
		}
	} else {
		t->modem.data_wanted = false;
		t->modem.data_status = true;
	}
	pthread_mutex_unlock(&t->lock);
	if (reason)
		log_warn("网络", "%s", reason);
}

#ifdef __linux__
/* UDP connect 只查询本机内核选路，不发送测试数据。在线仍须有平台应答。 */
static bool route_status(const struct platform_config *server, bool verbose)
{
	int fd = socket(AF_INET, SOCK_DGRAM, 0);
	struct sockaddr_in dst = { .sin_family = AF_INET, .sin_port = htons(server->port) };
	struct sockaddr_in local;
	socklen_t len = sizeof(local);
	bool ok = false;
	if (fd < 0) {
		if (verbose) log_fail("网络", errno, "无法查询路由");
		return false;
	}
	if (verbose) {
		const char *names[] = { "usb0", "eth0", "wlan0", "wwan0" };
		for (unsigned i = 0; i < sizeof(names) / sizeof(names[0]); ++i) {
			struct ifreq req = {0};
			char ip[INET_ADDRSTRLEN] = "无";
			strcpy(req.ifr_name, names[i]);
			if (ioctl(fd, SIOCGIFFLAGS, &req) == 0) {
				bool up = (req.ifr_flags & IFF_UP) != 0;
				if (ioctl(fd, SIOCGIFADDR, &req) == 0) {
					struct sockaddr_in addr;
					memcpy(&addr, &req.ifr_addr, sizeof(addr));
					inet_ntop(AF_INET, &addr.sin_addr, ip, sizeof(ip));
				}
				log_info("网络", "%s %s IPv4=%s", names[i], up ? "UP" : "DOWN", ip);
			} else if (!i) {
				log_warn("网络", "未找到 usb0，请检查 GobiNet 和 USB 枚举");
			}
		}
	}
	if (!server->ip[0] || !server->port) {
		if (verbose) log_info("网络", "还未配置平台地址和端口");
	} else if (inet_pton(AF_INET, server->ip, &dst.sin_addr) == 1 &&
	    connect(fd, (struct sockaddr *)&dst, sizeof(dst)) == 0 &&
	    getsockname(fd, (struct sockaddr *)&local, &len) == 0) {
		char ip[INET_ADDRSTRLEN];
		ok = true;
		if (verbose && inet_ntop(AF_INET, &local.sin_addr, ip, sizeof(ip)))
			log_info("网络", "到 %s 的路由已选择本机地址 %s，平台应答请查 info", server->ip, ip);
	} else if (verbose) {
		log_fail("网络", errno, "到 %s 无可用路由", server->ip);
	}
	close(fd);
	return ok;
}

static pid_t launch(const char *path, const char *apn, int *output)
{
	int p[2], flags;
	pid_t pid;
	if (pipe(p) < 0)
		return -1;
	flags = fcntl(p[0], F_GETFL);
	if (flags < 0 || fcntl(p[0], F_SETFL, flags | O_NONBLOCK) < 0)
		goto fail;
	pid = fork();
	if (pid < 0)
		goto fail;
	if (!pid) {
		/* fork 后只使用异步信号安全的系统调用。子进程不持有终端设备和 TCP 连接。 */
		sigset_t empty;
		char *argv[] = { (char *)path, "-i", "usb0", "-4", NULL, NULL, NULL };
		char *env[] = { "PATH=/sbin:/bin:/usr/sbin:/usr/bin", "LANG=C", NULL };
		int input = open("/dev/null", O_RDONLY);
		if (input < 0 || dup2(input, STDIN_FILENO) < 0 ||
		    dup2(p[1], STDOUT_FILENO) < 0 || dup2(p[1], STDERR_FILENO) < 0)
			_exit(126);
		for (int i = 3; i < 1024; ++i)
			close(i);
		sigemptyset(&empty);
		sigprocmask(SIG_SETMASK, &empty, NULL);
		if (*apn) {
			argv[4] = "-s";
			argv[5] = (char *)apn;
		}
		execve(path, argv, env);
		_exit(127);
	}
	close(p[1]);
	*output = p[0];
	return pid;
fail:
	flags = errno;
	close(p[0]);
	close(p[1]);
	errno = flags;
	return -1;
}

/* 厂商调试输出含卡号、设备标识等信息，只按已知事件打印中文提示。 */
static void read_progress(int fd, struct log_limit *limit)
{
	char buf[2049];
	for (int i = 0; i < 8; i++) {
		ssize_t n = read(fd, buf, sizeof(buf)-1);
		if (n <= 0) break;
		buf[n] = 0;
		if (strstr(buf, "SIM_ABSENT") || strstr(buf, "SIM_NOT_READY")) {
			if (log_due(limit, 1)) log_warn("网络", "SIM 卡缺失或尚未就绪");
		} else if (strstr(buf, "SIM_PIN")) {
			if (log_due(limit, 2)) log_warn("网络", "SIM 卡要求 PIN");
		} else if (strstr(buf, "requestSetupDataCall") && strstr(buf, "err")) {
			if (log_due(limit, 3)) log_warn("网络", "数据拨号失败，检查 SIM 数据业务、天线及 APN");
		} else if (strstr(buf, "No route items")) {
			if (log_due(limit, 4)) log_warn("网络", "usb0 未获得默认路由，检查网关或 DHCP");
		}
	}
}

static void stop_client(pid_t pid, int fd)
{
	int status;
	kill(pid, SIGINT);
	for (int i = 0; i < 40; ++i) {
		pid_t result = waitpid(pid, &status, WNOHANG);
		if (result == pid || (result < 0 && errno == ECHILD))
			return;
		read_progress(fd, &(struct log_limit){0});
		usleep(100000);
	}
	kill(pid, SIGKILL);
	while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {}
}

void *data_worker(void *arg)
{
	struct terminal *t = arg;
	pid_t pid = -1;
	int fd = -1;
	int64_t next_check = 0;
	struct log_limit limit = {0};
	bool previous = false;
	char current[64] = "";
	if (t->demo)
		return NULL;
	for (;;) {
		struct platform_config server;
		char path[PATH_MAX], apn[64];
		bool stop, want, status, online;
		pthread_mutex_lock(&t->lock);
		stop = t->stop;
		want = t->modem.data_wanted;
		status = t->modem.data_status;
		t->modem.data_status = false;
		online = t->data.online;
		server = t->platform;
		strcpy(apn, t->modem.data_apn);
		pthread_mutex_unlock(&t->lock);
		if (pid > 0 && (stop || !want || strcmp(current, apn))) {
			stop_client(pid, fd);
			close(fd);
			pid = -1;
			log_info("网络", "本程序启动的 4G 连接工具已退出");
		}
		if (stop) break;
		if (status) {
			log_info("网络", "4G 工具%s，qcqmi0 %s，平台%s", pid > 0 ? "运行中" : "未由本程序启动",
				 access("/dev/qcqmi0", F_OK) ? "不存在" : "存在", online ? "已应答" : "未应答");
			route_status(&server, true);
		}
		const char *problem = NULL;
		if (want && pid < 0) {
			if (route_status(&server, false))
				problem = "已有到平台的路由，未改动网络。请用 net status 和 info 查看状态";
			else if (access("/sys/class/net/usb0", F_OK) || access("/dev/qcqmi0", R_OK|W_OK))
				problem = "需要 usb0 和可读写的 /dev/qcqmi0，请检查模块和 GobiNet";
			else if (!program_file(path, "quectel-CM") || access(path, X_OK))
				problem = "程序目录缺少可执行的 quectel-CM，请安装与板卡兼容的厂商工具";
			else {
				pid = launch(path, apn, &fd);
				if (pid < 0)
					log_fail("网络", errno, "启动 quectel-CM 失败");
				else {
					strcpy(current, apn);
					next_check = now_ms() + 10000;
					previous = false;
					limit = (struct log_limit){0};
					log_info("网络", "正在通过 usb0 建立 4G 数据连接，输入 net status 查看进度");
				}
			}
		}
		if (pid > 0) {
			int code;
			read_progress(fd, &limit);
			pid_t ended = waitpid(pid, &code, WNOHANG);
			if (ended == pid || (ended < 0 && errno == ECHILD)) {
				if (ended == pid && WIFEXITED(code))
					log_warn("网络", "quectel-CM 退出码 %d", WEXITSTATUS(code));
				close(fd);
				pid = -1;
				problem = "4G 工具已退出，检查 GobiNet、SIM 和 APN 后可重新 net start";
			} else if (now_ms() >= next_check) {
				bool routed = route_status(&server, false);
				if (routed && !previous)
					log_info("网络", "到平台的路由已就绪，等待 TCP 连接与平台应答");
				if (!routed)
					log_warn("网络", "仍无平台路由，请检查 SIM、信号和 APN，输入 net status 查看");
				next_check = now_ms() + 30000;
				previous = routed;
			}
		}
		if (problem)
			log_warn("网络", "%s", problem);
		if (want && pid < 0) {
			pthread_mutex_lock(&t->lock);
			if (!strcmp(t->modem.data_apn, apn))
				t->modem.data_wanted = false;
			pthread_mutex_unlock(&t->lock);
		}
		usleep(100000);
	}
	return NULL;
}
#else
void *data_worker(void *arg)
{
	(void)arg;
	return NULL;
}
#endif
