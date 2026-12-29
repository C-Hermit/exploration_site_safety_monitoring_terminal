#ifndef TERMINAL_BEEP_IOCTL_H
#define TERMINAL_BEEP_IOCTL_H

#include <linux/ioctl.h>

#define BEEP_IOC_MAGIC 'B'
#define BEEP_ON            _IO(BEEP_IOC_MAGIC, 0)
#define BEEP_OFF           _IO(BEEP_IOC_MAGIC, 1)
/* 旧命令参数为半周期 tick 数，设置后立即发声。 */
#define BEEP_SET_FREQUENCY _IOW(BEEP_IOC_MAGIC, 2, int)
/* 新命令直接按 Hz 调节，保持当前开关状态。 */
#define BEEP_SET_HZ        _IOW(BEEP_IOC_MAGIC, 3, int)
#define BEEP_DEFAULT_HZ    3200
#define BEEP_MIN_HZ        100
#define BEEP_MAX_HZ        4000

#endif
