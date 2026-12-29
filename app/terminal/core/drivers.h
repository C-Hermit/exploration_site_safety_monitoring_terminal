#ifndef TERMINAL_DRIVERS_H
#define TERMINAL_DRIVERS_H

/* 仅在实板启动时调用；保留已加载模块，单项失败不阻断其余设备。 */
void prepare_drivers(void);

#endif
