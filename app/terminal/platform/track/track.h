#ifndef TERMINAL_TRACK_H
#define TERMINAL_TRACK_H

#include "core/snapshot.h"
#include <limits.h>

struct terminal;
/* 解析一行历史轨迹坐标。 */
int parse_point(const char *line, struct position *point, bool first);
/* 向轨迹上传线程提交一个文件任务。 */
void queue_path(struct terminal *t, const char *name);
void *upload_worker(void *arg);

#endif
