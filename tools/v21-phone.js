'use strict';

// 没有可复用的上行报文时，从平台配置生成两个各 6 字节的 BCD 字段。
function identityFromNumbers(sim, terminalId) {
    if (typeof sim !== 'string' || !/^\d{11}$/.test(sim) ||
        typeof terminalId !== 'string' || !/^\d{12}$/.test(terminalId))
        throw new Error('Expected an 11-digit SIM and a 12-digit terminal ID');
    return Buffer.from('0' + sim + terminalId, 'hex');
}

// 平台侧 0x8813 组帧示例。identity 来自已经校验、反转义的上行头第 4..15 字节。
// 保留两段各 6 字节的 BCD 原文，避免把 11 位 SIM 号拼进十六进制字符串。
function phoneCommand(identity, serial, phone) {
    if (typeof phone !== 'string' || !/^[0-9]{3,12}$/.test(phone))
        throw new Error('Invalid alarm phone');
    const body = Buffer.alloc(12);
    body.write(phone, 'ascii');
    return downlink(identity, serial, 0x8813, body);
}

// 所有下行都复制已验证的 12 字节身份，保留 SIM 前导零；在转义前算校验。
function downlink(identity, serial, id, body) {
    if (!Buffer.isBuffer(identity) || identity.length !== 12 ||
        !identity.every(b => (b >> 4) <= 9 && (b & 15) <= 9))
        throw new Error('Expected two six-byte BCD fields');
    if (!Number.isInteger(serial) || serial < 0 || serial > 65535)
        throw new Error('Invalid serial');
    const data = Buffer.alloc(22 + body.length);
    data.writeUInt16BE(id);
    data.writeUInt16BE(body.length, 2);
    identity.copy(data, 4);
    data.writeUInt16BE(serial, 16);
    body.copy(data, 22);
    const wire = [0x7e];
    for (const b of [...data, data.reduce((a, b) => a ^ b, 0)]) {
        if (b === 0x7e || b === 0x7d) wire.push(0x7d, b === 0x7e ? 2 : 1);
        else wire.push(b);
    }
    wire.push(0x7e);
    return Buffer.from(wire);
}

// 为每个已核验的终端连接建立一个回调。仅对平台已确认的实时 0x0200 调用，
// body 是解码后的消息体。send 发送完整帧，nextSerial 使用平台现有的流水号分配器。
// 报警期间号码只发送一次，解除后重新允许下发。历史轨迹不得驱动该回调。
function onLightReport(identity, phone, nextSerial, send) {
    let sent = false;
    return function afterAck(body) {
        if (!Buffer.isBuffer(body) || body.length < 28)
            throw new Error('Expected a validated live 0x0200 body');
        if (!(body.readUInt32BE(0) & (1 << 20))) {
            sent = false;
            return;
        }
        if (!sent) {
            send(phoneCommand(identity, nextSerial(), phone));
            sent = true;
        }
    };
}

// 平台按钮：开关仅接受布尔值，不能将字符串 '0' 误判成开启。
function switchCommand(identity, serial, target, on) {
    if (!['alarm', 'fan'].includes(target) || typeof on !== 'boolean')
        throw new Error('Invalid switch');
    return downlink(identity, serial, target === 'alarm' ? 0x8811 : 0x8812, Buffer.from([+on]));
}

// 云端核对完整帧与身份后调用，历史点、心跳和应答不更新实时卡片。
function webActuatorUpdate({ id, body, isLive }) {
    if (id !== 0x0200 || isLive !== true) return null;
    if (!Buffer.isBuffer(body) || body.length < 28) throw new Error('Short location body');
    const alarm = body.readUInt32BE(0), state = body.readUInt32BE(4);
    const beep = !!(alarm & 0x8000), flash = !!(alarm & 0x10000);
    const fan = !!(state & 0x00800000), relay = !!(state & 0x01000000);
    return { beep, flash, fan, relay, fanOrRelayOn: fan || relay, soundLightOn: beep || flash };
}

// 仅对已核验的实时 0x0200 消息体调用。无定位也要解析声光和风扇位。
function liveStatus(body) {
    if (!Buffer.isBuffer(body) || body.length < 28) throw new Error('Short location body');
    const alarm = body.readUInt32BE(0), state = body.readUInt32BE(4);
    return { beep: !!(alarm & 0x8000), flash: !!(alarm & 0x10000), fan: !!(state & 0x800000),
        lightAlarm: !!(alarm & 0x100000), alcoholAlarm: !!(alarm & 0x80000), gasAlarm: !!(alarm & 0x40000) };
}

module.exports = {
    identityFromNumbers, phoneCommand, onLightReport, switchCommand, liveStatus, webActuatorUpdate
};
