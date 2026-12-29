/* 一条 V2.1 连接由平台线程独占。应答、实时状态、历史批次和心跳共用流水号。 */
#include "platform/v21/v21.h"
#include "platform/network.h"
#include "platform/v21/protocol.h"
#include "platform/v21/commands.h"
#include <errno.h>
#include <poll.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#define ACK_TIMEOUT_MS 2000
#define MAX_ATTEMPTS 3
#define LIVE_INTERVAL_MS 30000
#define HEARTBEAT_MS 10000

enum request { NONE, LIVE, TRANSITION, HISTORY, PING };
enum completion { REQUEST_CONFIRMED, BATCH_REJECTED, CONNECTION_LOST };

struct session {
	struct terminal *t;
	int fd;
	uint16_t counter, serial, id;
	enum request pending;
	unsigned int dropped, ticket, history_count;
	int attempts, last_gps;
	bool last_gps_fault;
	int64_t deadline, next_live, next_ping;
	uint8_t frame[WIRE_MAX];
	size_t length;
	struct decoder decoder;
	struct log_limit reconnect, rejected, rejected_phone, stale_ack, first_report, refused;
	/* 只记录本次 TCP 连接的调试状态，开启 trace 时会包含完整报文 HEX。 */
	bool sent, eof, timed_out;
	unsigned int received;
	unsigned int rejection;
	const char *operation;
	unsigned int incident, dial_sources; /* 固定在待确认帧上，重发时沿用 */
	char report[REPORT_TEXT_SIZE];
	bool outputs_on, history_sent;
};

/* 仅本机显式开启时输出线上原始字节。调试输出不影响报文收发结果。 */
static void trace_bytes(struct terminal *t, const char *direction, const uint8_t *data, size_t n)
{
	static const char hex[] = "0123456789ABCDEF";
	char line[2 * WIRE_MAX + 1];
	size_t i;
	bool enabled;
	pthread_mutex_lock(&t->lock);
	enabled = t->protocol_trace;
	pthread_mutex_unlock(&t->lock);
	if (!enabled || n > WIRE_MAX)
		return;
	for (i = 0; i < n; ++i) {
		line[2 * i] = hex[data[i] >> 4];
		line[2 * i + 1] = hex[data[i] & 15];
	}
	line[2 * n] = '\0';
	log_info("协议帧", "V21 %s bytes=%zu hex=%s", direction, n, line);
}

/* TX 仅代表已完整提交 TCP，不代表平台确认。 */
static bool send_session_frame(struct session *c, const char *direction, const uint8_t *frame, size_t n)
{
	if (!send_all(c->fd, frame, n))
		return false;
	trace_bytes(c->t, direction, frame, n);
	return true;
}

/* 从待发 0x0200 消息体读取实际编码的位。应答到达前，采样值可能已恢复正常。 */
static void describe_report(struct session *c, const uint8_t *body, size_t n)
{
	const uint8_t *identity = c->t->link.identity;
	unsigned int alarm = dword(body), state = dword(body + 4);
	unsigned int beep = !!(alarm & ALARM_BUZZER), flash = !!(alarm & ALARM_FLASH);
	unsigned int fan = !!(state & STATUS_FAN);


	c->outputs_on = beep || flash || fan;
	snprintf(c->report, sizeof(c->report),
		 "流水号=%u 终端尾号=%02X%02X 蜂鸣器=%u 闪光=%u 风扇=%u "
		 "报警标志=0x%08X 状态=0x%08X UTC=%02X%02X%02X%02X%02X%02X 继电器=%u 体长=%u beep=%u flash=%u fan=%u",
		 c->serial, identity[10], identity[11], beep, flash, fan, alarm, state,
		 body[22], body[23], body[24], body[25], body[26], body[27],
		 (unsigned int)!!(state & STATUS_RELAY), (unsigned int)n, beep, flash, fan);
}

/* complete：完成一条 V2.1 请求并更新确认状态。 */
static void complete(struct session *c, enum completion result)
{
	struct terminal *t = c->t;
	bool success = result == REQUEST_CONFIRMED, was_online;
	pthread_mutex_lock(&t->lock);
	if (t->link.version != t->platform.version) {
		pthread_mutex_unlock(&t->lock);
		c->pending = NONE;
		return;
	}
	if (c->pending == HISTORY && t->upload.ticket == c->ticket && t->upload.state == BATCH_WAITING)
		t->upload.state = success ? BATCH_OK : BATCH_FAILED;
	if (c->pending == TRANSITION && success)
		acknowledge_report(&t->reports, c->dropped);
	/* 心跳和历史轨迹的应答不能覆盖现场状态。 */
	if (success && (c->pending == TRANSITION || c->pending == LIVE)) {
		/* 已解除、上一事件或其他报警源的迟到应答不能允许当前事件拨号。 */
		if (c->incident == t->data.incident)
			t->confirmed.dial_sources |= c->dial_sources & t->data.alarm_mask;
		strcpy(t->confirmed.latest, c->report);
		if (c->outputs_on)
			strcpy(t->confirmed.active, c->report);
	}
	was_online = t->data.online;
	/* 拒绝历史批次不代表连接异常，不影响实时报告。 */
	if (result != BATCH_REJECTED)
		t->data.online = success;
	pthread_mutex_unlock(&t->lock);
	if (success && !was_online) {
		network_event(t, 0, "已收到平台应答，连接在线");
		c->reconnect = (struct log_limit){0};
	}
	if (success && c->pending == LIVE && c->dial_sources)
		log_info("上报", "事件 #%u 实时报警已确认，ID=0x%04X %s",
			 c->incident, c->id, c->report);
	if (success && c->pending == TRANSITION)
		log_info("上报", "事件 #%u 状态变化已确认，ID=0x%04X %s",
			 c->incident, c->id, c->report);
	c->pending = NONE;
}

static bool handle_frame(struct session *c)
{
	struct terminal *t = c->t;
	const uint8_t *raw = c->decoder.bytes, *p = raw + HEADER_SIZE;
	uint16_t id = word(raw), n = word(raw + 2), response = TERMINAL_ACK;
	uint8_t reply[9] = {0}, frame[80];
	size_t len = 5;
	const char *problem;

	/* 只有消息 ID 和流水号同时匹配，才能结束当前请求。 */
	if (id == PLATFORM_ACK) {
		if (n == 5 && c->pending != NONE && word(p) == c->serial && word(p + 2) == c->id) {
			bool ok = p[4] == 0 || (c->id == LOCATION && p[4] == 4);
			/* 结果 0 表示成功，位置报警的 4 表示报警处理确认。 */
			if (!ok) {
				if (c->pending == HISTORY) {
					log_warn("轨迹", "0x0704 批次被平台拒绝，流水号=%u 结果码=%u", c->serial, p[4]);
					complete(c, BATCH_REJECTED);
					return true;
				}
				c->rejection = p[4];
				errno = EPROTO;
				return false;
			}
			complete(c, REQUEST_CONFIRMED);
			return true;
		}
		if (log_due(&c->stale_ack, 1)) {
			if (n != 5)
				log_warn("协议", "忽略 0x8001，消息体长度应为 5，收到 %u", n);
			else
				log_warn("协议", "忽略未匹配的应答 ID=0x%04X 流水号=%u", word(p + 2), word(p));
		}
		return true; /* 忽略迟到或重复的 ACK，不向 ACK 再回 ACK。 */
	}
	put_word(reply, word(raw + 16));
	put_word(reply + 2, id);
	problem = apply_v21_command(t, id, p, n, reply);
	if (reply[4])
		log_warn("下发", "拒绝 ID=0x%04X 流水号=%u 长度=%u 结果码=%u（%s）",
			 id, word(raw + 16), n, reply[4], problem ? problem : "参数错误");
	else if (id == ALARM_COMMAND)
		log_info("下发", "0x8811 seq=%u door_alarm=%u", word(raw + 16), *p);
	else if (id == ACCESS_COMMAND)
		log_info("下发", "0x8816 seq=%u access_granted=%u", word(raw + 16), *p);
	else if (id == FAN_COMMAND)
		log_info("下发", "0x8812 流水号=%u，已接受风扇%s请求 fan_request=%u", word(raw + 16), *p ? "开启" : "关闭", *p);
	else if (id == PHONE_COMMAND) {
		c->rejected_phone = (struct log_limit){0};
		log_info("下发", "0x8813 流水号=%u，已接收报警号码", word(raw + 16));
	} else if (id == TEMP_COMMAND)
		log_info("下发", "0x8819 允许温度 %d~%d m°C",
			 (int16_t)word(p + 2) * 10, (int16_t)word(p) * 10);
	else
		log_info("下发", "已接受 ID=0x%04X 流水号=%u", id, word(raw + 16));
	if (id == TEMP_COMMAND) {
		response = TEMP_ACK;
		len = 9;
	}
	len = encode_frame(frame, t->link.identity, response, c->counter++, reply, len);
	c->operation = "回复下发指令";
	return send_session_frame(c, "TX", frame, len);
}

/* 发送优先级依次为报警或状态变化、实时位置、历史批次、心跳。
 * 在锁内取副本，随后释放锁再组帧和发送，避免网络阻塞采样线程。
 */
static void select_request(struct session *c, int64_t now, struct snapshot *s,
			   struct position points[TRACK_BATCH_CAPACITY])
{
	struct terminal *t = c->t;

	pthread_mutex_lock(&t->lock);
	*s = t->data;
	if (t->link.version != t->platform.version) {
		pthread_mutex_unlock(&t->lock);
		return;
	}
	if (peek_report(&t->reports, s, &c->dropped)) {
		c->pending = TRANSITION;
	} else if (s->ready && (s->gps != c->last_gps || s->gps_fault != c->last_gps_fault ||
			       now >= c->next_live || (c->history_sent && !t->upload.path[0]))) {
		c->pending = LIVE;
	} else if (t->upload.state == BATCH_WAITING && !hold_history(s)) {
		c->pending = HISTORY;
		c->history_count = t->upload.count;
		memcpy(points, t->upload.points, c->history_count * sizeof(*points));
		c->ticket = t->upload.ticket;
	} else if (now >= c->next_ping) {
		c->pending = PING;
	}
	pthread_mutex_unlock(&t->lock);
}

static bool dispatch(struct session *c, int64_t now)
{
	struct terminal *t = c->t;
	struct snapshot s;
	struct position points[TRACK_BATCH_CAPACITY];
	uint8_t body[BODY_MAX];
	size_t n = 0;

	/* 报警或状态变化比心跳紧急：放弃尚未确认的心跳，优先发送变化帧。
	 * 迟到的心跳应答会因流水号不匹配而被忽略。
	 */
	if (c->pending == PING) {
		pthread_mutex_lock(&t->lock);
		if (t->link.version == t->platform.version && t->reports.count)
			c->pending = NONE;
		pthread_mutex_unlock(&t->lock);
	}

	/* 未确认时只能重发原帧，保留原流水号，累计三次超时后重连。 */
	if (c->pending != NONE) {
		if (now < c->deadline)
			return true;
		if (++c->attempts >= MAX_ATTEMPTS) {
			c->timed_out = true;
			errno = ETIMEDOUT;
			return false;
		}
		log_warn("上报", "等待应答超时 ID=0x%04X 流水号=%u，发送第 %d/%d 次",
			 c->id, c->serial, c->attempts + 1, MAX_ATTEMPTS);
		c->deadline = now + ACK_TIMEOUT_MS;
		c->operation = "重发";
		return send_session_frame(c, "TX-RETRY", c->frame, c->length);
	}

	select_request(c, now, &s, points);
	if (c->pending == NONE)
		return true;
	if (c->pending == HISTORY) {
		c->id = HISTORY_BATCH;
		n = history_batch_body(body, points, c->history_count);
		if (!n) {
			log_error("轨迹", "无法编码 0x0704 批次（%u 点）", c->history_count);
			complete(c, BATCH_REJECTED);
			return true;
		}
	} else if (c->pending == PING) {
		c->id = HEARTBEAT;
	} else {
		c->id = LOCATION;
		c->history_sent = false;
		c->incident = s.incident;
		c->dial_sources = s.alarm_mask & DIAL_ALARMS;
		if (!s.position.utc)
			s.position.utc = time(NULL);
		n = location_body(body, &s, &s.position);
		c->last_gps = s.gps;
		c->last_gps_fault = s.gps_fault;
		c->next_live = now + LIVE_INTERVAL_MS;
	}
	c->operation = "组帧";
	if (!n && c->id == LOCATION) {
		errno = EINVAL;
		return false;
	}
	c->serial = c->counter++;
	if (c->pending == TRANSITION || c->pending == LIVE)
		describe_report(c, body, n);
	c->length = encode_frame(c->frame, t->link.identity, c->id, c->serial, body, n);
	c->attempts = 0;
	c->deadline = now + ACK_TIMEOUT_MS;
	c->next_ping = now + HEARTBEAT_MS;
	c->operation = "发送";
	if (!send_session_frame(c, "TX", c->frame, c->length))
		return false;
	/* 取自同一份编码后的消息体，首八字节按大端顺序就是报警标志与状态。
	 * 默认输出状态变化和自动上报摘要，不输出完整身份、原帧或坐标。 */
	if (c->pending == TRANSITION) {
		log_info("上报", "TX 0x0200 事件 #%u %s", c->incident, c->report);
		if (s.alarm_mask && (s.beep < 0 || s.led < 0 || s.fan < 0))
			log_warn("上报", "联动设备异常（-1 表示不可用），蜂鸣器=%d 指示灯=%d 风扇=%d；闪光上报=%u",
				 s.beep, s.led, s.fan, (unsigned int)!!(dword(body) & ALARM_FLASH));
	}
	if (c->pending == LIVE)
		log_info("上报", "TX 0x0200 自动状态上报 %s", c->report);
	if (c->pending == HISTORY) {
		c->history_sent = true;
		log_info("轨迹", "TX 0x0704 流水号=%u 点数=%u 体长=%zu，等待批次确认",
			 c->serial, c->history_count, n);
	}
	/* send 成功只表明本机 TCP 栈接收了数据。收到匹配的 0x8001 后才置在线。 */
	if (!c->sent && c->id == LOCATION && log_due(&c->first_report, 1)) {
		if (!t->demo && body[22] < 0x20)
			log_warn("时钟", "UTC 年份早于 2020，请核对 date -u；平台近 1 小时可能查不到记录");
		log_info("平台", "TCP 已连接，已提交首帧 0x0200 流水号=%u 体长=%u 定位=%u UTC=%02X%02X%02X%02X%02X%02X，等待 0x8001",
			 c->serial, (unsigned int)n, (body[7] >> 1) & 1u,
			 body[22], body[23], body[24], body[25], body[26], body[27]);
	}
	c->sent = true;
	return true;
}

/* 丢帧不执行指令，也不打印身份或号码。号码帧单独限频，避免被其他坏帧掩盖。 */
static void report_rejected(struct session *c)
{
	static const char *const reasons[] = {
		[FRAME_SHORT] = "不足 22 字节头和 1 字节校验码",
		[FRAME_LENGTH] = "报文长度不匹配",
		[FRAME_ATTRIBUTES] = "不支持的消息体属性",
		[FRAME_CHECKSUM] = "校验和错误",
		[FRAME_IDENTITY] = "终端身份不匹配",
		[FRAME_SPLIT] = "不支持分包",
		[FRAME_ESCAPE] = "非法转义字节",
		[FRAME_TRUNCATED_ESCAPE] = "转义未完成",
		[FRAME_OVERFLOW] = "报文超过接收缓冲区"
	};
	struct terminal *t = c->t;
	const struct decoder *d = &c->decoder;
	const uint8_t *p = d->bytes;
	size_t n = d->rejected_size;
	bool phone = n >= 2 && word(p) == PHONE_COMMAND;
	char message[sizeof(t->modem.phone_error)];

	/* 只有收到结束符且头和校验码齐全，才能按帧长反推实际体长。 */
	if (n < 2)
		snprintf(message, sizeof(message), "%s，已解码 %zu 字节", reasons[d->rejected], n);
	else if (n < HEADER_SIZE + 1 || d->rejected == FRAME_ESCAPE ||
		 d->rejected == FRAME_TRUNCATED_ESCAPE || d->rejected == FRAME_OVERFLOW)
		snprintf(message, sizeof(message), "%s，ID=0x%04X 已解码 %zu 字节",
			 reasons[d->rejected], word(p), n);
	else
		snprintf(message, sizeof(message),
			 "%s，ID=0x%04X 流水号=%u 属性=0x%04X 声明体长=%u 实际体长=%zu",
			 reasons[d->rejected], word(p), word(p + 16), word(p + 2),
			 word(p + 2) & BODY_MAX, n - HEADER_SIZE - 1);
	/* 特征仅用于提示平台修正 BCD 编码，禁止拼接坏帧用于控制或拨号。 */
	if (d->rejected == FRAME_LENGTH && n >= HEADER_SIZE &&
	    n == HEADER_SIZE + (size_t)(word(p + 2) & BODY_MAX) &&
	    (t->link.identity[0] >> 4) == 0) {
		size_t i;
		for (i = 0; i < 12; ++i) {
			uint8_t b = (i ? (p[3 + i] << 4) : 0) | (p[4 + i] >> 4);
			if (b != t->link.identity[i])
				break;
		}
		if (i == 12) {
			size_t used = strlen(message);
			snprintf(message + used, sizeof(message) - used, "，疑似 SIM 的 BCD 缺前导 0 [SIM_BCD_SHIFT]");
		}
	}
	if (phone) {
		pthread_mutex_lock(&t->lock);
		if (t->link.version == t->platform.version)
			strcpy(t->modem.phone_error, message);
		pthread_mutex_unlock(&t->lock);
	}
	if (log_due(phone ? &c->rejected_phone : &c->rejected, d->rejected))
		log_warn("协议", "丢弃 V2.1 帧，%s [DROP]", message);
}

static bool exchange(struct session *c)
{
	struct pollfd p = { .fd = c->fd, .events = POLLIN };
	uint8_t data[1024];
	ssize_t n, i;
	int ready;
	if (!dispatch(c, now_ms()))
		return false;
	c->operation = "等待数据";
	ready = poll(&p, 1, 20);
	if (ready <= 0)
		return !ready || errno == EINTR;
	c->operation = "接收";
	n = recv(c->fd, data, sizeof(data), 0);
	if (!n) {
		/* 正常结束读流与 RST 是两种情况。EOF 时 errno 没有意义。 */
		c->eof = true;
		return false;
	}
	if (n < 0)
		return errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK;
	c->received += (unsigned int)n;
	/* TCP 读取块可能包含半帧、整帧或多帧；记录实际 RX 字节块，绝不回写收到的数据。 */
	trace_bytes(c->t, "RX", data, (size_t)n);
	for (i = 0; i < n; ++i) {
		if (decode_byte(&c->decoder, data[i], c->t->link.identity) && !handle_frame(c))
			return false;
		if (c->decoder.rejected)
			report_rejected(c);
	}
	return true;
}

static void report_disconnect(struct session *c, int error)
{
	struct terminal *t = c->t;
	const char *reason;

	if (c->rejection) {
		network_failure(t, &c->refused, 0,
				"0x8001 应答失败 ID=0x%04X 流水号=%u 结果码=%u，将重连",
				c->id, c->serial, c->rejection);
		return;
	}
	if (c->eof) {
		reason = "对端关闭连接(EOF)";
		error = 0;
	} else if (error == ECONNRESET) {
		reason = "连接被重置(RST)";
	} else if (c->timed_out) {
		reason = "等待 0x8001 超时";
	} else {
		reason = NULL;
	}
	if (c->pending != NONE)
		network_failure(t, &c->reconnect, error,
				"%s%s ID=0x%04X 流水号=%u 本连接收到%u字节，将重连",
				reason ? reason : c->operation, reason ? "" : "失败",
				c->id, c->serial, c->received);
	else
		network_failure(t, &c->reconnect, error, "%s%s，将重连",
				reason ? reason : c->operation, reason ? "" : "失败");
}

void *v21_worker(void *arg)
{
	struct terminal *t = arg;
	struct session c = { .t = t };
	while (!session_ended(t)) {
		int i;
		c.fd = connect_server(&t->link);
		if (c.fd >= 0) {
			int error;
			c.eof = c.sent = c.timed_out = false;
			c.received = c.rejection = 0;
			c.operation = "连接";
			memset(&c.decoder, 0, sizeof(c.decoder));
			c.next_live = 0;
			c.next_ping = now_ms() + HEARTBEAT_MS;
			while (!session_ended(t) && exchange(&c)) {}
			error = errno;
			if (!session_ended(t))
				report_disconnect(&c, error);
			close(c.fd);
			complete(&c, CONNECTION_LOST);
		} else {
			int error = errno;
			network_failure(t, &c.reconnect, error, "TCP 连接失败，1 秒后重试");
		}
		for (i = 0; i < 10 && !session_ended(t); ++i)
			usleep(100000);
	}
	return NULL;
}
