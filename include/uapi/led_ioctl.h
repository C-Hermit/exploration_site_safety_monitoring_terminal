#ifndef TERMINAL_LED_IOCTL_H
#define TERMINAL_LED_IOCTL_H

#include <linux/ioctl.h>

#define LED_MAGIC 'L'
#define LED_ON	_IOW(LED_MAGIC, 0, int)
#define LED_OFF	_IOW(LED_MAGIC, 1, int)


#define RED_LED   'r'
#define GREEN_LED 'g'
#define BLUE_LED  'b'

#endif
