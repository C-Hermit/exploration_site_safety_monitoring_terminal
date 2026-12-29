#ifndef TERMINAL_PROTOCOL_H
#define TERMINAL_PROTOCOL_H

#include "core/snapshot.h"
#include <stddef.h>

enum message_id {
	TERMINAL_ACK = 0x0001, HEARTBEAT = 0x0002, TEMP_ACK = 0x0019,
	LOCATION = 0x0200, HISTORY_BATCH = 0x0704, PLATFORM_ACK = 0x8001,
	ALARM_COMMAND = 0x8811, FAN_COMMAND = 0x8812, PHONE_COMMAND = 0x8813,
	ACCESS_COMMAND = 0x8816, WORK_COMMAND = 0x8818, TEMP_COMMAND = 0x8819
};

/* 消息 ID(2)、属性(2)、设备身份(12)、流水号(2)、分包字段(4)。
 * 本程序使用未分包帧，最后四字节为 0。最坏情况每个字节都需要转义。
 */
#define HEADER_SIZE 22
#define BODY_MAX 1023
#define PHONE_BODY_SIZE 12
/* 截图所示的 0x0200 报警标志 DWORD 位号（报警 DWORD 偏移 0）。 */
#define ALARM_EMERGENCY BIT_OF(0)
#define ALARM_OVERSPEED BIT_OF(1)
#define ALARM_FATIGUE BIT_OF(2)
#define ALARM_GNSS_FAULT BIT_OF(4)
#define ALARM_ANTENNA_DISCONNECTED BIT_OF(5)
#define ALARM_BUZZER BIT_OF(15)
#define ALARM_FLASH BIT_OF(16)
#define ALARM_FLAME BIT_OF(17)
#define ALARM_HAZARDOUS_GAS BIT_OF(18)
#define ALARM_ALCOHOL BIT_OF(19)
#define ALARM_LIGHT BIT_OF(20)
#define ALARM_COLLISION BIT_OF(29)
#define ALARM_ROLLOVER BIT_OF(30)

/* 截图所示的 0x0200 状态 DWORD 位号（状态 DWORD 偏移 4）。 */
#define STATUS_ACC BIT_OF(0)
#define STATUS_FIX BIT_OF(1)
#define STATUS_SAMPLE_BOX_DOOR BIT_OF(22)
#define STATUS_FAN BIT_OF(23)
#define STATUS_RELAY BIT_OF(24)
#define STATUS_ACCESS_GRANTED BIT_OF(25)
#define STATUS_INSTRUMENT_DOOR BIT_OF(26)
#define STATUS_CORE_BOX_UNLOCKED BIT_OF(27)

/* 项目有车辆附加数据时可用的定位扩展状态位。 */
#define STATUS_GPS BIT_OF(18)
#define STATUS_BDS BIT_OF(19)
#define LOCATION_BODY_MAX 44
#define RAW_MAX (HEADER_SIZE + BODY_MAX + 1)
#define WIRE_MAX (2 * RAW_MAX + 2)

enum frame_error {
	FRAME_OK, FRAME_SHORT, FRAME_LENGTH, FRAME_ATTRIBUTES, FRAME_CHECKSUM,
	FRAME_IDENTITY, FRAME_SPLIT, FRAME_ESCAPE, FRAME_TRUNCATED_ESCAPE, FRAME_OVERFLOW
};

struct decoder {
	uint8_t bytes[RAW_MAX];
	size_t used;
	bool in_frame, escaped;
	enum frame_error rejected;
	size_t rejected_size; /* 出错时已反转义的字节数，不含首尾 7E */
};

/* word：从大端序协议缓冲区读取 16 位整数。 */
static inline uint16_t word(const uint8_t *p)
{
	return ((uint16_t)p[0] << 8) | p[1];
}

/* dword：从大端序协议缓冲区读取 32 位整数。 */
static inline uint32_t dword(const uint8_t *p)
{
	return ((uint32_t)word(p) << 16) | word(p + 2);
}

/* put_word：按大端序写入一个 16 位协议字段。 */
static inline void put_word(uint8_t *p, uint16_t n)
{
	p[0] = n >> 8;
	p[1] = n;
}

/* 编码一条带转义和校验的 V2.1 协议帧。 */
size_t encode_frame(uint8_t *out, const uint8_t *identity, uint16_t id, uint16_t serial,
		    const uint8_t *body, size_t length);
/* 输入一个字节并在收到完整合法帧时返回 true。 */
bool decode_byte(struct decoder *d, uint8_t byte, const uint8_t *identity);
/* 根据快照和定位点构造位置消息体。 */
size_t location_body(uint8_t *body, const struct snapshot *s, const struct position *point);
/* 构造未分包的 0x0704 消息体。空批次、编码失败或超限时返回 0。 */
size_t history_batch_body(uint8_t body[BODY_MAX], const struct position *points, size_t count);
#endif
