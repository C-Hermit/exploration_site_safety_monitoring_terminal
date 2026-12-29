/* 开线程前准备随包驱动。模块由内核管理，程序退出时不卸载。 */
#include "core/drivers.h"

#if defined(TERMINAL_BOARD) && defined(__linux__) && defined(__arm__)
#include "core/terminal.h"
#include <errno.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

/* 只从固定系统目录执行工具，不经 shell，也不搜索当前目录。 */
static void run_tool(const char *tool, const char *arg)
{
	pid_t pid = fork();
	int status;

	if (pid < 0) {
		log_fail("驱动", errno, "无法启动 %s", tool);
		return;
	}
	if (!pid) {
		if (!strcmp(tool, "insmod")) {
			execl("/sbin/insmod", tool, arg, (char *)NULL);
			execl("/bin/insmod", tool, arg, (char *)NULL);
		} else {
			execl("/sbin/mdev", tool, arg, (char *)NULL);
			execl("/bin/mdev", tool, arg, (char *)NULL);
		}
		execl("/bin/busybox", "busybox", tool, arg, (char *)NULL);
		_exit(127);
	}
	while (waitpid(pid, &status, 0) < 0) {
		if (errno == EINTR)
			continue;
		log_fail("驱动", errno, "等待 %s 失败", tool);
		return;
	}
	if (!WIFEXITED(status))
		log_error("驱动", "%s %s 异常终止", tool, arg);
	else if (WEXITSTATUS(status))
		log_error("驱动", "%s %s 失败（退出码 %d），请检查系统工具、模块版本和 dmesg",
			  tool, arg, WEXITSTATUS(status));
	else
		log_info("驱动", "%s %s 成功", tool, arg);
}

/* 优先识别已注册设备，兼容内建驱动及模块名中连字符转下划线的情况。 */
void prepare_drivers(void)
{
	static const struct {
		const char *file, *module, *device;
		bool motor;
	} drivers[] = {
		{ "drivers/adc_driver.ko", "/sys/module/adc_driver", "/sys/class/misc/adc", false },
		{ "drivers/beep_driver.ko", "/sys/module/beep_driver", "/sys/class/misc/beep", false },
		{ "drivers/dc_motor_driver.ko", "/sys/module/dc_motor_driver", "/sys/class/misc/dc_motor", true },
		{ "drivers/key-zlg72128.ko", "/sys/module/key_zlg72128", "/sys/class/misc/zlg72128-0", false }
	};
	char path[PATH_MAX];
	size_t i;

	if (geteuid() != 0) {
		log_warn("驱动", "非 root 用户，跳过自动加载和 mdev，使用现有设备节点");
		return;
	}
	if (access("/sys/module", X_OK) != 0) {
		log_fail("驱动", errno, "无法检查已加载模块，请确认 sysfs 已挂载，跳过自动加载");
		return;
	}
	for (i = 0; i < sizeof(drivers) / sizeof(drivers[0]); ++i) {
		if (!access(drivers[i].module, F_OK) || !access(drivers[i].device, F_OK))
			continue;
		if (drivers[i].motor && (!access("/sys/module/relay_driver", F_OK) ||
					 !access("/sys/class/misc/relay", F_OK))) {
			log_warn("驱动", "继电器与电机共用 GPIOC30，跳过加载 dc_motor_driver");
			continue;
		}
		if (!program_file(path, drivers[i].file)) {
			log_error("驱动", "无法定位 %s，请检查 /proc 挂载和路径长度", drivers[i].file);
			continue;
		}
		if (access(path, R_OK) != 0) {
			log_fail("驱动", errno, "无法读取 %s", path);
			continue;
		}
		run_tool("insmod", path);
	}
	/* 即使模块已加载，冷启动后 /dev 也可能尚未创建节点。 */
	run_tool("mdev", "-s");
}
#else
/* 主机程序不改变系统驱动和设备节点。 */
void prepare_drivers(void)
{
}
#endif
