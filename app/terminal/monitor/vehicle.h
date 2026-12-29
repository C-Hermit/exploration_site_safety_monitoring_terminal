#ifndef TERMINAL_VEHICLE_H
#define TERMINAL_VEHICLE_H

#include "core/snapshot.h"

/* 读取并校验一行车辆附加数据。 */
bool read_vehicle(const char *path, struct vehicle_data *vehicle);

#endif
