#include "platform/v21/protocol.h"
#include <string.h>

/* put_dword：按大端序写入一个 32 位协议字段。 */
static void put_dword(uint8_t *p, uint32_t n)
{
	put_word(p, n >> 16);
	put_word(p + 2, n);
}

/* checksum：计算协议帧头和消息体的校验字节。 */
static uint8_t checksum(const uint8_t *p, size_t n)
{
	uint8_t sum = 0;
	while (n--)
		sum ^= *p++;
	return sum;
}

/* V2.1 固定头为 22 字节。先对未转义的头和消息体异或校验，再转义 7D 和 7E。 */
size_t encode_frame(uint8_t *out, const uint8_t *identity, uint16_t id, uint16_t serial,
		    const uint8_t *body, size_t length)
{
	uint8_t raw[RAW_MAX] = {0};
	size_t n = 0, i;
	if (length > BODY_MAX)
		return 0;
	put_word(raw, id);
	put_word(raw + 2, length);
	memcpy(raw + 4, identity, 12);
	put_word(raw + 16, serial);
	if (length)
		memcpy(raw + HEADER_SIZE, body, length);
	length += HEADER_SIZE;
	raw[length] = checksum(raw, length);
	out[n++] = 0x7e;
	for (i = 0; i <= length; ++i) {
		if (raw[i] == 0x7e || raw[i] == 0x7d) {
			out[n++] = 0x7d;
			out[n++] = raw[i] == 0x7e ? 2 : 1;
		} else {
			out[n++] = raw[i];
		}
	}
	out[n++] = 0x7e;
	return n;
}

/* 属性低 10 位才是体长。其余位非零时仍拒收，单独说明原因。 */
static enum frame_error check_frame(const uint8_t *p, size_t n, const uint8_t *identity)
{
	if (n < HEADER_SIZE + 1)
		return FRAME_SHORT;
	if ((word(p + 2) & BODY_MAX) != n - HEADER_SIZE - 1)
		return FRAME_LENGTH;
	if (checksum(p, n))
		return FRAME_CHECKSUM;
	if (memcmp(p + 4, identity, 12))
		return FRAME_IDENTITY;
	if ((word(p + 2) & 0x2000) || word(p + 18) || word(p + 20))
		return FRAME_SPLIT;
	if (word(p + 2) & ~BODY_MAX)
		return FRAME_ATTRIBUTES;
	return FRAME_OK;
}

/* TCP 可能拆包或粘包。逐字节保留解码状态，遇到 7E 时校验上一帧并重新同步。 */
bool decode_byte(struct decoder *d, uint8_t byte, const uint8_t *identity)
{
	d->rejected = FRAME_OK;
	if (byte == 0x7e) {
		bool good = false;
		if (d->in_frame && (d->used || d->escaped)) {
			d->rejected = d->escaped ? FRAME_TRUNCATED_ESCAPE :
				check_frame(d->bytes, d->used, identity);
			good = d->rejected == FRAME_OK;
			if (!good)
				d->rejected_size = d->used;
		}
		d->used = 0;
		d->in_frame = true;
		d->escaped = false;
		return good;
	}
	if (!d->in_frame)
		return false;
	if (d->escaped) {
		d->escaped = false;
		if (byte != 1 && byte != 2) {
			d->rejected = FRAME_ESCAPE;
			d->rejected_size = d->used;
			d->in_frame = false;
			return false;
		}
		byte = byte == 1 ? 0x7d : 0x7e;
	} else if (byte == 0x7d) {
		d->escaped = true;
		return false;
	}
	if (d->used == sizeof(d->bytes)) {
		d->rejected = FRAME_OVERFLOW;
		d->rejected_size = d->used;
		d->in_frame = false;
	} else
		d->bytes[d->used++] = byte;
	return false;
}

/* 按截图位号将本地报警映射到 0x0200 的报警 DWORD。 */
static uint32_t alarm_flags(const struct snapshot *s)
{
	uint32_t flags = 0;
	unsigned int mask = s->alarm_mask;
	if (s->work_status == 1) flags |= ALARM_FATIGUE;
	if (s->gps_fault) flags |= ALARM_GNSS_FAULT;
	if (report_beep(s) == 1) flags |= ALARM_BUZZER;
	if (report_flash(s)) flags |= ALARM_FLASH;
	if (mask & (BIT_OF(GAS) | BIT_OF(METHANE) | BIT_OF(SULFIDE))) flags |= ALARM_HAZARDOUS_GAS;
	if (mask & BIT_OF(ALCOHOL)) flags |= ALARM_ALCOHOL;
	if (mask & BIT_OF(LIGHT)) flags |= ALARM_LIGHT;
	return flags;
}

static uint32_t microdegrees(double v)
{
	return (uint32_t)((v < 0 ? -v : v) * 1000000.0 + 0.0000001);
}

/* s 为 NULL 表示历史轨迹，保留该点的定位和时间，不带当前报警位。 */
size_t location_body(uint8_t *body, const struct snapshot *s, const struct position *point)
{
	struct tm tm;
	uint32_t state = 0;
	const struct vehicle_data *v = s && s->vehicle.valid ? &s->vehicle : NULL;
	size_t n = 28;
	int i, fields[6];
	memset(body, 0, n);
	if (s) {
		put_dword(body, alarm_flags(s));
		/* 风扇联动兼容平台的继电器位；这里只组帧，不驱动继电器硬件。 */
		if (s->fan == 1) state |= STATUS_FAN | STATUS_RELAY;
		if (v && v->acc) state |= STATUS_ACC;
		if (v && v->relay) state |= STATUS_RELAY;
		if (s->access_granted) state |= STATUS_ACCESS_GRANTED;
	}
	/* 未定位时保留清零的定位字段，不清除报警、联动状态或 UTC。 */
	if (!s || s->gps == 1) {
		state |= STATUS_FIX;
		if (v && v->gps_used) state |= STATUS_GPS;
		if (v && v->bds_used) state |= STATUS_BDS;
		if (point->lat < 0) state |= BIT_OF(2);
		if (point->lon < 0) state |= BIT_OF(3);
		put_dword(body + 8, microdegrees(point->lat));
		put_dword(body + 12, microdegrees(point->lon));
		put_word(body + 16, v ? v->altitude : point->altitude);
		put_word(body + 18, point->speed);
		put_word(body + 20, point->heading);
	}
	put_dword(body + 4, state);
	if (!gmtime_r(&point->utc, &tm))
		return 0;
	/* 位置体偏移 22 至 27 是 UTC 时间，按年月日时分秒逐项转 BCD。 */
	fields[0] = (tm.tm_year + 1900) % 100;
	fields[1] = tm.tm_mon + 1;
	fields[2] = tm.tm_mday;
	fields[3] = tm.tm_hour;
	fields[4] = tm.tm_min;
	fields[5] = tm.tm_sec;
	for (i = 0; i < 6; ++i)
		body[22 + i] = fields[i] / 10 * 16 + fields[i] % 10;
	/* 车辆附加项和历史点分开取值。无有效输入时省略相应项。 */
	if (v || (!s && point->detailed)) {
		body[n++] = 0x01;
		body[n++] = 4;
		put_dword(body + n, v ? v->mileage : point->mileage);
		n += 4;
		if (v) {
			body[n++] = 0x30;
			body[n++] = 1;
			body[n++] = v->signal;
		}
		if (state & STATUS_FIX) {
			body[n++] = 0x31;
			body[n++] = 1;
			body[n++] = v ? v->satellites : point->satellites;
		}
	}
	if (s && (s->enabled & BIT_OF(TEMPERATURE))) {
		int mc = s->reading[TEMPERATURE];
		if (mc >= -327680 && mc <= 327670) {
			body[n++] = 0xe1;
			body[n++] = 2;
			put_word(body + n, (uint16_t)((mc + (mc < 0 ? -5 : 5)) / 10));
			n += 2;
		}
	}

	return n;
}

/* 批头为 WORD 点数 + BYTE 类型，后接多组 WORD 长度 + 0x0200 位置消息体。 */
size_t history_batch_body(uint8_t body[BODY_MAX], const struct position *points, size_t count)
{
	size_t used = 3, i;

	if (!count)
		return 0;
	for (i = 0; i < count; ++i) {
		uint8_t item[LOCATION_BODY_MAX];
		size_t len = location_body(item, NULL, &points[i]);
		if (!len || len + 2 > BODY_MAX - used)
			return 0;
		put_word(body + used, len);
		memcpy(body + used + 2, item, len);
		used += 2 + len;
	}
	put_word(body, count);
	body[2] = 0; /* 普通批量上传，不标记为断线盲区补报。 */
	return used;
}
