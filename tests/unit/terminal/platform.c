#include "suite.h"
#include "monitor/inputs.h"
#include "monitor/vehicle.h"
#include "platform/track/track.h"
#include "platform/v21/commands.h"
#include "platform/v21/protocol.h"
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

/* report_overflow：验证上报队列满载时的淘汰和确认行为。 */
static void report_overflow(void)
{
	struct terminal t = { .lock = PTHREAD_MUTEX_INITIALIZER };
	struct snapshot s;
	unsigned int i;
	/* 模拟队首正等待应答时又发生一次溢出。旧 ACK 必须保留新的队首。 */
	pthread_mutex_lock(&t.lock);
	for (i = 1; i <= REPORT_CAPACITY; i++) {
		t.data.incident = i;
		queue_report(&t);
	}
	{
		unsigned int dropped;
		assert(peek_report(&t.reports, &s, &dropped) && s.incident == 1);
		t.data.incident++;
		queue_report(&t);
		acknowledge_report(&t.reports, dropped);
		assert(t.reports.dropped == 1 && t.reports.count == REPORT_CAPACITY);
		assert(peek_report(&t.reports, &s, &dropped) && s.incident == 2);
		acknowledge_report(&t.reports, dropped);
		assert(t.reports.count == REPORT_CAPACITY - 1);
		assert(peek_report(&t.reports, &s, &dropped) && s.incident == 3);
	}
	pthread_mutex_unlock(&t.lock);
	pthread_mutex_destroy(&t.lock);
}

static void protocol(void)
{
	static const uint8_t expected[] = {
		0x7e,0,2,0,0, 9,0x11,0x11,0x22,0x22,1, 9,0x11,0x11,0x22,0x22,1,
		0,1,0,0,0,0,3,0x7e
	};
	uint8_t frame[WIRE_MAX], body[LOCATION_BODY_MAX];
	const uint8_t *identity = expected + 5;
	struct decoder decoder = {0};
	struct position p;
	size_t i, n;
	n = encode_frame(frame, identity, HEARTBEAT, 1, NULL, 0);
	assert(n == sizeof(expected) && !memcmp(frame, expected, n));
	n = encode_frame(frame, identity, FAN_COMMAND, 0x7e7d, expected, sizeof(expected));
	for (i = 0; i < n; i++)
		assert(decode_byte(&decoder, frame[i], identity) == (i == n - 1));
	assert(word(decoder.bytes + 16) == 0x7e7d);
	assert(!memcmp(decoder.bytes + HEADER_SIZE, expected, sizeof(expected)));
	/* 短帧不得从上帧残留字节推断头部，异常转义后须能重新同步。 */
	assert(!decode_byte(&decoder, 0x88, identity));
	assert(!decode_byte(&decoder, 0x7e, identity));
	assert(decoder.rejected == FRAME_SHORT && decoder.rejected_size == 1);
	assert(!decode_byte(&decoder, 0x7d, identity));
	assert(!decode_byte(&decoder, 0x7e, identity));
	assert(decoder.rejected == FRAME_TRUNCATED_ESCAPE && decoder.rejected_size == 0);
	/* 仅改属性高位并同步调整校验。体长仍为零，必须拒绝分包或保留位。 */
	memcpy(frame, expected, sizeof(expected));
	frame[3] ^= 0x20;
	frame[sizeof(expected) - 2] ^= 0x20;
	for (i = 0; i < sizeof(expected); ++i)
		assert(!decode_byte(&decoder, frame[i], identity));
	assert(decoder.rejected == FRAME_SPLIT && decoder.rejected_size == HEADER_SIZE + 1);
	frame[3] ^= 0x60;
	frame[sizeof(expected) - 2] ^= 0x60;
	for (i = 0; i < sizeof(expected); ++i)
		assert(!decode_byte(&decoder, frame[i], identity));
	assert(decoder.rejected == FRAME_ATTRIBUTES);
	for (i = 0; i < sizeof(expected); ++i)
		assert(decode_byte(&decoder, expected[i], identity) == (i == sizeof(expected) - 1));
	assert(decoder.rejected == FRAME_OK);
	assert(parse_point("260101 020304 -115.25 -38.5 20 3.2 45 12 4.5", &p, true) == 1);
	assert(location_body(body, NULL, &p) == 37 && body[7] == 14);
	assert(!memcmp(body + 22, "\x25\x12\x31\x18\x03\x04", 6));
	assert(parse_point("260229 124500 10 10 20 1 2 3 4", &p, true) < 0);
	assert(parse_point("100.2,35.8", &p, true) == 1 && !p.detailed);
}

/* 批次长度、内嵌定位体、时间、协议 ID 和 10 位体长边界。 */
static void history_batches(void)
{
	static const uint8_t identity[12] = {0};
	struct position points[TRACK_BATCH_CAPACITY + 1];
	struct decoder decoder = {0};
	uint8_t body[BODY_MAX], frame[WIRE_MAX];
	const uint8_t *first, *second;
	size_t i, n;

	assert(parse_point("260101 020304 -115.25 -38.5 20 3.2 45 12 4.5", &points[0], true) == 1);
	assert(parse_point("100.25,35.5", &points[1], false) == 1);
	points[1].utc = points[0].utc + 1;
	assert(!history_batch_body(body, points, 0));
	n = history_batch_body(body, points, 2);
	assert(n == 72 && word(body) == 2 && body[2] == 0 && word(body + 3) == 37);
	first = body + 5;
	assert(!dword(first) && dword(first + 4) == 14);
	assert(dword(first + 8) == 38500000 && dword(first + 12) == 115250000);
	assert(word(first + 16) == 20 && word(first + 18) == 32 && word(first + 20) == 45);
	assert(!memcmp(first + 22, "\x25\x12\x31\x18\x03\x04", 6));
	assert(word(first + 28) == 0x0104 && dword(first + 30) == 45);
	assert(word(first + 34) == 0x3101 && first[36] == 12);
	assert(word(first + 37) == 28);
	second = first + 39;
	assert(!dword(second) && dword(second + 4) == STATUS_FIX);
	assert(dword(second + 8) == 35500000 && dword(second + 12) == 100250000);
	assert(!memcmp(second + 22, "\x25\x12\x31\x18\x03\x05", 6));
	for (i = 1; i < sizeof(points) / sizeof(*points); ++i)
		points[i] = points[0];
	assert(!history_batch_body(body, points, TRACK_BATCH_CAPACITY + 1));
	n = history_batch_body(body, points, TRACK_BATCH_CAPACITY);
	assert(n == 1017 && word(body) == TRACK_BATCH_CAPACITY);
	{
		size_t wire = encode_frame(frame, identity, HISTORY_BATCH, 0x7e7d, body, n);
		assert(wire > n && wire <= WIRE_MAX);
		for (i = 0; i < wire; ++i)
			assert(decode_byte(&decoder, frame[i], identity) == (i == wire - 1));
		assert(word(decoder.bytes) == 0x0704 && word(decoder.bytes + 2) == n);
		assert(word(decoder.bytes + 16) == 0x7e7d && !dword(decoder.bytes + 18));
		assert(!memcmp(decoder.bytes + HEADER_SIZE, body, n));
	}
}

/* 分别验证气体、酒精、光照及联动设备的位映射。 */
static void alarm_bit_mapping(void)
{
	struct snapshot s = { .led = ALARM, .beep = 1, .fan = 1, .gps = 1 };
	struct position point = { .lon = 114.5, .lat = 38.0, .utc = 1798147697 };
	uint8_t body[LOCATION_BODY_MAX];

	/* 图示要求危险气体 bit18、酒精 bit19、光照 bit20；执行器位于状态 DWORD。 */
	s.alarm_mask = BIT_OF(GAS);
	assert(location_body(body, &s, &point) >= 28);
	assert(dword(body) == (ALARM_BUZZER | ALARM_FLASH | ALARM_HAZARDOUS_GAS));
	assert(!(dword(body) & (ALARM_FLAME | ALARM_ALCOHOL | ALARM_LIGHT)));

	s.alarm_mask = BIT_OF(ALCOHOL);
	assert(location_body(body, &s, &point) >= 28);
	assert(dword(body) == (ALARM_BUZZER | ALARM_FLASH | ALARM_ALCOHOL));

	s.alarm_mask = BIT_OF(LIGHT);
	assert(location_body(body, &s, &point) >= 28);
	assert(dword(body) == (ALARM_BUZZER | ALARM_FLASH | ALARM_LIGHT));

	assert(dword(body + 4) == (STATUS_FIX | STATUS_FAN | STATUS_RELAY));
	assert(ALARM_FLAME == (1u << 17) && STATUS_SAMPLE_BOX_DOOR == (1u << 22));
	assert(STATUS_FAN == (1u << 23) && STATUS_RELAY == (1u << 24));
	assert(STATUS_ACCESS_GRANTED == (1u << 25) && STATUS_INSTRUMENT_DOOR == (1u << 26));
	assert(STATUS_CORE_BOX_UNLOCKED == (1u << 27));

	/* 环境联动的首条基本定位体不依赖灯线程，也不依赖有效定位。 */
	static const struct { enum sensor source; uint32_t alarm; } cases[] = {
		{ LIGHT, 0x00118000 }, { ALCOHOL, 0x00098000 }, { GAS, 0x00058000 },
		{ METHANE, 0x00058000 }, { SULFIDE, 0x00058000 }
	};
	s.gps = 0;
	s.led = -1;
	for (size_t i = 0; i < sizeof(cases) / sizeof(*cases); ++i) {
		s.alarm_mask = BIT_OF(cases[i].source);
		assert(location_body(body, &s, &point) == 28);
		assert(dword(body) == cases[i].alarm);
		assert(dword(body + 4) == 0x01800000);
	}

	/* 远程停风扇不解除声光。蜂鸣器或风扇失败不伪报为开启。 */
	s.alarm_mask = BIT_OF(LIGHT);
	s.fan = 0;
	assert(location_body(body, &s, &point) == 28 && dword(body) == 0x00118000 && !dword(body + 4));
	s.beep = s.fan = -1;
	assert(location_body(body, &s, &point) == 28 && dword(body) == 0x00110000 && !dword(body + 4));

	/* 保留非环境报警的旧语义；试鸣和试转不能制造闪光报警。 */
	s.alarm_mask = BIT_OF(TEMPERATURE);
	s.beep = 1;
	assert(location_body(body, &s, &point) == 28 && dword(body) == 0x00008000);
	s.alarm_mask = 0;
	s.beep_testing = true;
	s.fan = 1;
	assert(location_body(body, &s, &point) == 28 && !dword(body) && dword(body + 4) == 0x01800000);
	s.beep = s.fan = 0;
	s.beep_testing = false;
	assert(location_body(body, &s, &point) == 28 && !dword(body) && !dword(body + 4));
}

/* 模拟器故障样式（合成测试数据）：错误号码帧必须丢弃，随后仍能识别流水号 38 的位置应答。 */
static void light_exchange(const struct snapshot *live, const uint8_t *identity)
{
	static const uint8_t expected[] = {
		0x7e, 0x02, 0x00, 0x00, 0x2c, 0x09, 0x11, 0x11, 0x22, 0x22,
		0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x42, 0x00, 0x26, 0x00,
		0x00, 0x00, 0x00, 0x00, 0x11, 0x80, 0x00, 0x01, 0x8c, 0x00,
		0x03, 0x00, 0xbc, 0x61, 0x4e, 0x05, 0xe3, 0x0a, 0x78, 0x00,
		0x48, 0x00, 0x00, 0x00, 0x00, 0x26, 0x12, 0x28, 0x01, 0x01,
		0x09, 0x01, 0x04, 0x00, 0x00, 0x00, 0x00, 0x30, 0x01, 0x1a,
		0x31, 0x01, 0x0c, 0xe1, 0x02, 0x01, 0x90, 0x67, 0x7e,
	};
	static const uint8_t ack[] = {
		0x7e, 0x80, 0x01, 0x00, 0x05, 0x09, 0x11, 0x11, 0x22, 0x22,
		0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x42, 0x68, 0x52, 0x00,
		0x00, 0x00, 0x00, 0x00, 0x26, 0x02, 0x00, 0x00, 0xd0, 0x7e,
	};
	struct decoder decoder = {0};
	uint8_t body[LOCATION_BODY_MAX], frame[WIRE_MAX];
	const uint8_t *reply = decoder.bytes + HEADER_SIZE;
	size_t i, n = location_body(body, live, &live->position);

	assert(n == 44 && encode_frame(frame, identity, LOCATION, 38, body, n) == sizeof(expected));
	assert(!memcmp(frame, expected, sizeof(expected)));
	/* 用合成号码构造声明 12 字节、实际 11 字节的错误帧。 */
	n = encode_frame(frame, identity, PHONE_COMMAND, 1, (const uint8_t *)"12345678901", PHONE_BODY_SIZE - 1);
	assert(n && frame[4] == PHONE_BODY_SIZE - 1);
	frame[4] = PHONE_BODY_SIZE;
	for (i = 0; i < n; ++i)
		assert(!decode_byte(&decoder, frame[i], identity));
	assert(decoder.rejected == FRAME_LENGTH);
	for (i = 0; i < sizeof(ack); ++i)
		assert(decode_byte(&decoder, ack[i], identity) == (i == sizeof(ack) - 1));
	assert(word(decoder.bytes) == PLATFORM_ACK && word(decoder.bytes + 2) == 5);
	assert(word(decoder.bytes + 16) == 26706);
	assert(word(reply) == 38 && word(reply + 2) == LOCATION && reply[4] == 0);
	puts("V2.1 seq=38 matched all 69 bytes, XOR=67; malformed 8813 rejected, 8001 ACK accepted");
}

/* 用实际车辆文件解析、传感器和定位字段组帧，并验证缺测时的降级行为。 */
static void live_report(void)
{
	static const uint8_t expected[] = {
		0x7e, 0x02, 0x00, 0x00, 0x2c, 0x09, 0x11, 0x11, 0x22, 0x22,
		0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x42, 0x00, 0x1e, 0x00,
		0x00, 0x00, 0x00, 0x00, 0x11, 0x80, 0x00, 0x01, 0x8c, 0x00,
		0x03, 0x00, 0xbc, 0x61, 0x4e, 0x05, 0xe3, 0x0a, 0x78, 0x00,
		0x48, 0x00, 0x00, 0x00, 0x00, 0x26, 0x12, 0x24, 0x21, 0x28,
		0x17, 0x01, 0x04, 0x00, 0x00, 0x00, 0x00, 0x30, 0x01, 0x1a,
		0x31, 0x01, 0x0c, 0xe1, 0x02, 0x01, 0x90, 0x44, 0x7e,
	};
	struct snapshot live = {
		.alarm_mask = BIT_OF(LIGHT), .beep = 1, .fan = 1, .led = ALARM, .gps = 1,
		.enabled = BIT_OF(TEMPERATURE), .reading = {[TEMPERATURE] = 4000},
		.position = {.lon = 98.765432, .lat = 12.345678, .utc = 1798147697}
	};
	uint8_t body[LOCATION_BODY_MAX], frame[WIRE_MAX];
	char path[] = "test-vehicle-XXXXXX";
	const char fields[] = "1 1 1 1 0 26 12 72\n";
	int fd = mkstemp(path);
	size_t n;
	assert(fd >= 0);
	assert(write(fd, fields, sizeof(fields) - 1) == (ssize_t)sizeof(fields) - 1);
	close(fd);
	assert(read_vehicle(path, &live.vehicle));
	n = location_body(body, &live, &live.position);
	assert(n == 44 && dword(body) == 0x00118000 && dword(body + 4) == 0x018c0003);
	assert(encode_frame(frame, expected + 5, LOCATION, 30, body, n) == sizeof(expected));
	assert(!memcmp(frame, expected, sizeof(expected)));
	live.position.utc = 1798419669; /* 2026-12-28 01:01:09 UTC */
	light_exchange(&live, expected + 5);
	/* 保留联调帧长度与 UTC 布局，以模拟身份和坐标逐字节校验上报及应答。 */
	static const uint8_t seq58[] = {
		0x7e, 0x02, 0x00, 0x00, 0x2c, 0x09, 0x11, 0x11, 0x22, 0x22,
		0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x42, 0x00, 0x3a, 0x00,
		0x00, 0x00, 0x00, 0x00, 0x11, 0x80, 0x00, 0x01, 0x8c, 0x00,
		0x03, 0x00, 0xbc, 0x61, 0x4e, 0x05, 0xe3, 0x0a, 0x78, 0x00,
		0x48, 0x00, 0x00, 0x00, 0x00, 0x26, 0x12, 0x28, 0x03, 0x02,
		0x24, 0x01, 0x04, 0x00, 0x00, 0x00, 0x00, 0x30, 0x01, 0x1a,
		0x31, 0x01, 0x0c, 0xe1, 0x02, 0x01, 0x90, 0x57, 0x7e,
	};
	static const uint8_t ack58[] = {
		0x7e, 0x80, 0x01, 0x00, 0x05, 0x09, 0x11, 0x11, 0x22, 0x22,
		0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x42, 0x9e, 0xc6, 0x00,
		0x00, 0x00, 0x00, 0x00, 0x3a, 0x02, 0x00, 0x00, 0xae, 0x7e,
	};
	struct decoder decoder = {0};
	live.position.utc = 1798426944;
	n = location_body(body, &live, &live.position);
	assert(n == 44 && encode_frame(frame, expected + 5, LOCATION, 58, body, n) == sizeof(seq58));
	assert(!memcmp(frame, seq58, sizeof(seq58)));
	for (size_t i = 0; i < sizeof(ack58); ++i)
		assert(decode_byte(&decoder, ack58[i], expected + 5) == (i == sizeof(ack58) - 1));
	assert(word(decoder.bytes) == PLATFORM_ACK && word(decoder.bytes + 16) == 40646);
	assert(word(decoder.bytes + HEADER_SIZE) == 58 && word(decoder.bytes + HEADER_SIZE + 2) == LOCATION);
	assert(decoder.bytes[HEADER_SIZE + 4] == 0);
	puts("V2.1 seq=58 matched 69 bytes, XOR=57, 8001 ACK confirmed");
	live.fan = 0;
	assert(location_body(body, &live, &live.position) == 44 && dword(body + 4) == 0x010c0003);
	live.vehicle.relay = false;
	live.fan = 1;
	live.position.speed = 123;
	live.position.heading = 270;
	assert(location_body(body, &live, &live.position) == 44 && dword(body + 4) == 0x018c0003);
	assert(dword(body + 8) == 12345678 && dword(body + 12) == 98765432);
	assert(word(body + 16) == 72 && word(body + 18) == 123 && word(body + 20) == 270);
	/* 失锁后不能使用上一轮定位，报警、时间和独立车辆状态仍继续上报。 */
	live.gps = 0;
	assert(location_body(body, &live, &live.position) == 41 && dword(body + 4) == 0x01800001);
	assert(!(dword(body + 4) & STATUS_FIX));
	assert(!memcmp(body + 8, (uint8_t[14]){0}, 14));
	assert(dword(body) == 0x00118000);
	assert(!memcmp(body + 22, (uint8_t[]){0x26, 0x12, 0x28, 0x03, 0x02, 0x24}, 6));
	assert(body[37] == 0xe1);
	fd = open(path, O_APPEND | O_WRONLY);
	assert(fd >= 0 && write(fd, "9", 1) == 1);
	close(fd);
	assert(!read_vehicle(path, &live.vehicle) && !live.vehicle.valid && !live.vehicle.acc);
	assert(!unlink(path));
	live.reading[TEMPERATURE] = NO_READING;
	assert(location_body(body, &live, &live.position) == 28 &&
	       dword(body + 4) == (STATUS_FAN | STATUS_RELAY));
	live.fan = -1;
	assert(location_body(body, &live, &live.position) == 28 && !dword(body + 4));
	puts("V2.1 seq=30 matched all 69 bytes, body=44, alarm=00118000 state=018C0003 XOR=44");
}

static void stale_control(void)
{
	struct terminal t = { .lock = PTHREAD_MUTEX_INITIALIZER };
	uint8_t on = 1, off = 0, reply[9] = {0};
	t.control.fan_available = true;
	t.platform.version = t.link.version = 1;
	assert(!apply_v21_command(&t, FAN_COMMAND, &on, 1, reply) && !reply[4] && t.control.fan_on);
	assert(!apply_v21_command(&t, FAN_COMMAND, &off, 1, reply) && !reply[4] && !t.control.fan_on);
	assert(!apply_v21_command(&t, ALARM_COMMAND, &on, 1, reply) && reply[4] == 0 && t.control.remote_alarm);
	assert(!apply_v21_command(&t, ACCESS_COMMAND, &on, 1, reply) && !reply[4] && t.control.access_granted);
	assert(!apply_v21_command(&t, FAN_COMMAND, &off, 0, reply) && reply[4] == 2);
	t.platform.version = 2;
	assert(apply_v21_command(&t, FAN_COMMAND, &on, 1, reply));
	assert(reply[4] == 1 && !t.control.fan_on);
	t.link = t.platform;
	memset(reply, 0, sizeof(reply));
	assert(!apply_v21_command(&t, FAN_COMMAND, &on, 1, reply));
	assert(!reply[4] && t.control.fan_on);
	pthread_mutex_destroy(&t.lock);
}

void test_platform(void)
{
	protocol();
	history_batches();
	alarm_bit_mapping();
	live_report();
	report_overflow();
	stale_control();
}
