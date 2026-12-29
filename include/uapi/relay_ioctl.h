#ifndef TERMINAL_RELAY_IOCTL_H
#define TERMINAL_RELAY_IOCTL_H

#include <linux/ioctl.h>

/* FS6818M4 expansion board, D16. */
#define RELAY_ON    _IO('R', 0)
#define RELAY_OFF   _IO('R', 1)
#define RELAY_STATE _IOR('R', 2, int)

#endif
