#ifndef TERMINAL_GPS_H
#define TERMINAL_GPS_H

struct terminal;
/* GNSS 控制和拨号共用 AT 串口，定位报文使用独立的 GPS 串口。 */
/* 向 AT 工作线程提交 GPS 控制请求。 */
void request_gps(struct terminal *t, const char *action);
/* 读取 GPS 串口并发布定位状态。 */
void *gps_worker(void *arg);

/* 1 表示已定位，0 表示未定位，-1 表示无效或非 RMC 语句。 */
/* 返回 RMC 语句的定位状态，错误或非 RMC 返回 -1。 */
int rmc_fix(const char *line);
#endif
