/*******************************************************************************
* Copyright (c) 2001-2018 Guangzhou ZHIYUAN Electronics Stock Co., Ltd.
* All rights reserved.
*
* Contact information:
* web site:    http://www.zlg.cn/
* e-mail:      epc@zlgmcu.com
*******************************************************************************/

#ifndef TERMINAL_ZLG72128_IOCTL_H
#define TERMINAL_ZLG72128_IOCTL_H

#include <linux/ioctl.h>

#define ZLG72128_MAGIC                  'F'

/* 八位一帧，段码按寄存器 0x10 至 0x17 排列。保留原单字符 ioctl。 */
#define ZLG72128_DIGITS 8
struct zlg72128_frame {
	unsigned char segments[ZLG72128_DIGITS];
};
#define ZLG72128_DISPLAY_FRAME _IOW(ZLG72128_MAGIC, 12, struct zlg72128_frame)

#define ZLG72128_DIGITRON_DISP_CTRL			_IOC(_IOC_WRITE,ZLG72128_MAGIC,0,0)
#define ZLG72128_DIGITRON_DISP_CHAR			_IOC(_IOC_WRITE,ZLG72128_MAGIC,1,0)
#define ZLG72128_DIGITRON_DISP_STR			_IOC(_IOC_WRITE,ZLG72128_MAGIC,2,0)
#define ZLG72128_DIGITRON_DISP_NUM			_IOC(_IOC_WRITE,ZLG72128_MAGIC,3,0)
#define ZLG72128_DIGITRON_DISPBUF_SET		_IOC(_IOC_WRITE,ZLG72128_MAGIC,4,0)
#define ZLG72128_DIGITRON_SEG_CTRL			_IOC(_IOC_WRITE,ZLG72128_MAGIC,5,0)
#define ZLG72128_DIGITRON_FLASH_CTRL		_IOC(_IOC_WRITE,ZLG72128_MAGIC,6,0)
#define ZLG72128_DIGITRON_FLASH_TIME_CFG	_IOC(_IOC_WRITE,ZLG72128_MAGIC,7,0)
#define ZLG72128_DIGITRON_SHIFT				_IOC(_IOC_WRITE,ZLG72128_MAGIC,8,0)
#define ZLG72128_DIGITRON_DISP_RESET		_IOC(_IOC_WRITE,ZLG72128_MAGIC,9,0)
#define ZLG72128_DIGITRON_DISP_TEST			_IOC(_IOC_WRITE,ZLG72128_MAGIC,10,0)
#define ZLG72128_DIGITRON_RESET				_IOC(_IOC_WRITE,ZLG72128_MAGIC,11,0)
#define ZLG72128_DIGITRON_KEY_READ			_IOR(ZLG72128_MAGIC,1,int)

#endif
