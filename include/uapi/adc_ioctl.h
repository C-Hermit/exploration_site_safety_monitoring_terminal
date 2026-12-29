#ifndef TERMINAL_ADC_IOCTL_H
#define TERMINAL_ADC_IOCTL_H

#include <linux/ioctl.h>

/* The channel number is passed by value, not by pointer. */
#define ADC_SET_CHANNEL _IO('A', 0)

#endif
