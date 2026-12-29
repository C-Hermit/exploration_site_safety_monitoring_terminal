'use strict';
// A separate, loopback-only protocol implementation for testing the terminal.
const assert = require('node:assert/strict');
const net = require('node:net');
const { spawn } = require('node:child_process');
const { once } = require('node:events');
const { setTimeout: sleep } = require('node:timers/promises');
const fs = require('node:fs');
const path = require('node:path');

const identity = Buffer.from('091111222201091111222201', 'hex');
const xor = bytes => bytes.reduce((sum, byte) => sum ^ byte, 0);

function historyItems(body) {
    assert(body.length >= 3 && body.length <= 1023);
    const count = body.readUInt16BE();
    assert(count > 0 && count <= 26);
    assert.equal(body[2], 0);
    const points = [];
    let offset = 3;
    for (let i = 0; i < count; ++i) {
        const n = body.readUInt16BE(offset);
        offset += 2;
        assert(n >= 28 && offset + n <= body.length);
        points.push(body.subarray(offset, offset + n));
        offset += n;
    }
    assert.equal(offset, body.length);
    return points;
}
function packet(id, serial, body, attributes = body.length) {
    const data = Buffer.alloc(22 + body.length);
    data.writeUInt16BE(id);
    data.writeUInt16BE(attributes, 2);
    identity.copy(data, 4);
    data.writeUInt16BE(serial, 16);
    body.copy(data, 22);
    const bytes = [0x7e];
    for (const b of [...data, xor(data)]) {
        if (b === 0x7d || b === 0x7e) bytes.push(0x7d, b - 0x7c);
        else bytes.push(b);
    }
    return Buffer.from([...bytes, 0x7e]);
}

async function until(predicate, error, limit = 6000) {
    for (let i = 0; i < limit; i += 25) {
        if (predicate()) return;
        await sleep(25);
    }
    throw Error(error);
}


/* 在本机依次复现两次正常关闭、一次否定应答和一次恢复。检查限频时 info 仍更新。 */
async function checkDisconnects(exe) {
    let child, peer, attempt = 0, log = '';
    const server = net.createServer(socket => {
        peer = socket;
        const index = attempt++;
        socket.on('error', () => {});
        let data = Buffer.alloc(0);
        socket.on('data', part => {
            data = Buffer.concat([data, part]);
            if (data.length < 2 || data.at(-1) !== 0x7e) return;
            const bytes = [];
            for (let i = 1; i < data.length - 1; ++i) {
                bytes.push(data[i] === 0x7d ? 0x7c + data[++i] : data[i]);
            }
            data = Buffer.alloc(0);
            const raw = Buffer.from(bytes);
            assert.equal(xor(raw), 0);
            assert.equal(raw.readUInt16BE(), 0x200);
            assert.equal(raw.readUInt16BE(2), 28);
            assert.deepEqual(raw.subarray(4, 16), identity);
            assert.equal(raw.readUInt16BE(16), index);
            if (index < 2) {
                socket.end();
                return;
            }
            const ack = Buffer.from([0, index, 2, 0, index === 2 ? 2 : 0]);
            socket.write(packet(0x8001, 10 + index, ack));
        });
    });
    try {
        server.listen(0, '127.0.0.1');
        await once(server, 'listening');
        child = spawn(exe, ['--demo']);
        child.stdout.setEncoding('utf8').on('data', t => { log += t; });
        child.stderr.pipe(process.stderr);
        const send = line => child.stdin.write(line + '\n');
        send('set PLATFORM_IP 127.0.0.1\nset PLATFORM_PORT ' + server.address().port +
             '\nset TERMINAL_PHONE 91111222201\nset TERMINAL_ID 091111222201\napply');
        await until(() => log.includes('对端关闭连接(EOF)'), 'EOF missing');
        assert.match(log, /TCP 已连接，已提交首帧 0x0200 流水号=0 体长=28 定位=0 UTC=\d{12}/);
        assert(!log.includes('errno=104') && !log.includes('已收到平台应答'));
        await until(() => attempt >= 2, 'second EOF not reached');
        for (let i = 0; i < 16 && !log.includes('流水号=1 本连接收到0字节'); i++) {
            send('info');
            await sleep(40);
        }
        assert.match(log, /平台 127\.0\.0\.1:\d+ 对端关闭连接\(EOF\) ID=0x0200 流水号=1 本连接收到0字节/);
        assert.match(log, /网络=0/);
        assert.equal((log.match(/\[平台\].*对端关闭连接/g) || []).length, 1);
        await until(() => attempt >= 3, 'negative ACK not reached');
        for (let i = 0; i < 16 && !log.includes('结果码=2'); i++) {
            send('info');
            await sleep(40);
        }
        assert.match(log, /0x8001 应答失败 ID=0x0200 流水号=2 结果码=2/);
        await until(() => log.includes('已收到平台应答'), 'recovery missing');
        assert.doesNotMatch(log, /91111222201|091111222201/);
        send('quit');
        await until(() => child.exitCode !== null, 'shutdown failed');
        assert.equal(child.exitCode, 0);
        console.log('V2.1 EOF, fresh info, negative ACK and recovery passed');
    } catch (error) {
        console.error(log.slice(-1750));
        throw error;
    } finally {
        if (child?.exitCode === null) child.kill('SIGKILL');
        peer?.destroy();
        server.close();
    }
}

const {
    identityFromNumbers, phoneCommand, onLightReport, switchCommand, liveStatus, webActuatorUpdate
} = require('../../tools/v21-phone');

function checkWebActuators() {
    const statusBody = (alarm, state) => {
        const body = Buffer.alloc(28);
        body.writeUInt32BE(alarm, 0);
        body.writeUInt32BE(state, 4);
        return body;
    };
    const live = body => webActuatorUpdate({ id: 0x0200, body, isLive: true });
    const disabled = { beep: false, flash: false, fan: false, relay: false,
        fanOrRelayOn: false, soundLightOn: false };
    // 旧版实板只置风扇位，网页仍应显示开；新版无定位时两位都能读取。
    const board = statusBody(0x00098000, 0x00800000);
    assert.deepEqual(live(board), { ...disabled, beep: true, flash: true, fan: true,
        fanOrRelayOn: true, soundLightOn: true });
    assert.deepEqual(live(statusBody(0x00098000, 0x01800000)), { ...live(board), relay: true });
    // 模拟器扩展体：风扇和继电器分别读取；选填项不改变状态位含义。
    const extended = Buffer.concat([statusBody(0x00098000, 0x018c0003),
        Buffer.from('01040000000030011a31010ce1020190', 'hex')]);
    assert.equal(extended.length, 44);
    assert.deepEqual(live(extended), { ...live(board), relay: true });
    assert.deepEqual(live(statusBody(0, 0x01000000)), { ...disabled, relay: true, fanOrRelayOn: true });
    assert.deepEqual(live(statusBody(0x00008000, 0)), { ...disabled, beep: true, soundLightOn: true });
    assert.deepEqual(live(statusBody(0, 0)), disabled);
    assert.equal(webActuatorUpdate({ id: 0x0200, body: statusBody(0, 2), isLive: false }), null);
    assert.equal(webActuatorUpdate({ id: 0x0002, body: Buffer.alloc(0), isLive: true }), null);
    assert.throws(() => live(Buffer.alloc(27)), /Short location body/);
}

async function main() {
    checkWebActuators();
    await checkDisconnects(process.argv[2]);
    assert.equal(packet(2, 1, Buffer.alloc(0)).toString('hex'),
        '7e00020000091111222201091111222201000100000000037e');
    const fixedIdentity = identityFromNumbers('12345678901', '123456789012');
    assert.equal(fixedIdentity.toString('hex'), '012345678901123456789012');
    assert.throws(() => identityFromNumbers('1234567890', '123456789012'));
    assert.throws(() => identityFromNumbers('12345678901', '12345678901'));
    assert.throws(() => identityFromNumbers('12345678901', '12345678901a'));
    assert.throws(() => identityFromNumbers(12345678901, '123456789012'));
    // 这些独立样本不需要转义：核对精确帧长、身份边界、流水号、消息体和 XOR。
    const fixedCommands = [
        [switchCommand(fixedIdentity, 0x1234, 'alarm', true), 0x8811, 0x1234, Buffer.from([1])],
        [switchCommand(fixedIdentity, 0x1235, 'fan', false), 0x8812, 0x1235, Buffer.from([0])],
        [phoneCommand(fixedIdentity, 0x1236, '12345678901'), 0x8813, 0x1236,
            Buffer.from('12345678901\0', 'ascii')]
    ];
    for (const [wire, id, serial, body] of fixedCommands) {
        assert.equal(wire[0], 0x7e);
        assert.equal(wire.at(-1), 0x7e);
        assert.equal(wire.length, 25 + body.length);
        const raw = wire.subarray(1, -1);
        assert.equal(raw.readUInt16BE(0), id);
        assert.equal(raw.readUInt16BE(2), body.length);
        assert.equal(raw.subarray(4, 16).toString('hex'), '012345678901123456789012');
        assert.equal(raw.readUInt16BE(16), serial);
        assert.equal(raw.readUInt32BE(18), 0);
        assert.deepEqual(raw.subarray(22, -1), body);
        assert.equal(xor(raw), 0, 'complete BCD command checksum');
    }
    const configuredIdentity = identityFromNumbers('91111222201', '091111222201');
    assert.deepEqual(configuredIdentity, identity);
    const off = switchCommand(configuredIdentity, 5, 'fan', false);
    assert.equal(switchCommand(identity, 3, 'alarm', false).toString('hex'),
        '7e88110001091111222201091111222201000300000000009b7e');
    assert.throws(() => switchCommand(identity, 1, 'fan', '0'));
    assert.equal(liveStatus(Buffer.from('0011800001800000' + '00'.repeat(20), 'hex')).fan, true);
    assert.equal(off.toString('hex'), '7e88120001091111222201091111222201000500000000009e7e');
    let secondPeer, secondServer, beforeAlarmAck, delayedAlarmAck;
    let peer, processHandle, output = '', connections = 0, last = -1, withheld, holdPing = false, pingAck;
    const reports = [], replies = [], batches = [];
    let rejectBatch = 0;
    const server = net.createServer(socket => {
        peer = socket;
        connections++;
        let raw = [], escape = false;
        socket.on('error', () => {});
        socket.on('data', chunk => {
            for (const b of chunk) {
                if (b === 0x7d) {
                    escape = true;
                    continue;
                }
                if (b !== 0x7e) {
                    if (escape) assert([1, 2].includes(b));
                    raw.push(escape ? 0x7c + b : b);
                    escape = false;
                    continue;
                }
                if (!raw.length) continue;
                const frame = Buffer.from(raw);
                raw = [];
                assert.equal(xor(frame), 0);
                assert.deepEqual(frame.subarray(4, 16), identity);
                assert.equal(frame.readUInt32BE(18), 0);
                const id = frame.readUInt16BE(), serial = frame.readUInt16BE(16);
                const body = frame.subarray(22, -1);
                assert.equal(frame.readUInt16BE(2), body.length);
                assert.equal(serial, (++last) & 0xffff);
                if (id === 1 || id === 0x19) {
                    replies.push([id, body.toString('hex')]);
                    continue;
                }
                const ack = Buffer.alloc(5);
                ack.writeUInt16BE(serial);
                ack.writeUInt16BE(id, 2);
                if (id === 2) {
                    assert.equal(body.length, 0);
                    if (holdPing) {
                        pingAck = packet(0x8001, 70, ack);
                        holdPing = false;
                        continue;
                    }
                } else if (id === 0x0704) {
                    batches.push(historyItems(body));
                    if (batches.length === 1) {
                        withheld = packet(0x8001, 0x7e, ack);
                        const wrongSerial = Buffer.from(ack);
                        wrongSerial.writeUInt16BE((serial + 1) & 0xffff);
                        socket.write(packet(0x8001, 0x7c, wrongSerial));
                        ack.writeUInt16BE(0x0200, 2); // Neither a matching ID nor a matching serial alone is enough.
                    } else if (batches.length === rejectBatch) {
                        ack[4] = 3;
                    }
                } else {
                    assert.equal(id, 0x0200);
                    assert.equal(body.readUInt32BE(4) & 2, 0, 'history must not use the live message ID');
                    reports.push(body);
                }
                const response = packet(0x8001, 0x7d, ack);
                if (beforeAlarmAck && id === 0x200 && (body.readUInt32BE(0) & (1 << 20))) {
                    // 等现场恢复后再确认触发帧，验证短报警的开启和解除均被保留。
                    delayedAlarmAck = response;
                    socket.write(beforeAlarmAck);
                    beforeAlarmAck = undefined;
                } else {
                    socket.write(response);
                }
            }
        });
    });
    try {
        server.listen(0, '127.0.0.1');
        await once(server, 'listening');
        processHandle = spawn(process.argv[2], ['--demo']);
        processHandle.stdout.setEncoding('utf8').on('data', text => { output += text; });
        processHandle.stderr.pipe(process.stderr);
        const cmd = s => processHandle.stdin.write(s + '\n');
        cmd('set PLATFORM_PROTOCOL v21\r\nset PLATFORM_IP 127.0.0.1');
        cmd('set PLATFORM_PORT=' + server.address().port);
        cmd('set TERMINAL_PHONE 91111222201\nset TERMINAL_ID 091111222201');
        cmd('set ALLOWED_PHONE 12345678901\nset LIGHT_TRIP low:500\nconfig');
        await until(() => output.includes('待应用'), 'missing config preview');
        assert.equal(connections, 0);
        assert(!output.includes('91111222201') && !output.includes('12345678901'));
        cmd('apply');
        const lastReport = () => reports.at(-1);
        const alarm = () => lastReport().readUInt32BE(0);
        const state = () => lastReport().readUInt32BE(4);
        await until(() => reports.length, 'no initial 0200');
        assert.equal(alarm(), 0);
        // 不打开 HEX 跟踪，也能在控制台看到状态不变时的 30 秒位置上报。
        await until(() => output.includes('连接在线'), 'initial location ACK missing');
        const periodicMark = output.length, reportCount = reports.length;
        const periodicStart = performance.now();
        const periodicLine = /TX 0x0200 自动状态上报 流水号=\d+ .*报警标志=0x00000000 状态=0x00000000 UTC=[0-9A-F]{12}/;
        await until(() => reports.length > reportCount && periodicLine.test(output.slice(periodicMark)),
            '30-second location report or console log missing', 38000);
        assert(performance.now() - periodicStart >= 28500, 'periodic report sent too early');
        assert.doesNotMatch(output.slice(periodicMark), /V21 TX bytes=/);
        console.log('V2.1 30-second status and default console logging passed');
        // 试转上报风扇及继电器兼容位；不触发声光报警或拨号。
        cmd('diagnostic fan');
        await until(() => state() === 0x01800000 && !alarm(), 'test fan not started');
        await until(() => !state() && !alarm(), 'test fan did not stop');
        // 坏帧不能阻塞后续应答，也不能使未确认的状态提前显示为已确认。
        const digits = Buffer.from('12345678901');
        beforeAlarmAck = Buffer.concat([
            packet(0x8812, 40, Buffer.alloc(0), 1),
            packet(0x8813, 41, digits, 12)
        ]);
        cmd('sample light 279');
        await until(() => delayedAlarmAck && output.includes('事件 #1 等待本次报警 0x0200 的平台确认') &&
            output.includes('ID=0x8813 流水号=41'), 'missing alarm or bad frame');
        const opening = lastReport();
        assert.equal(opening.length, 28);
        assert.deepEqual(opening.subarray(8, 22), Buffer.alloc(14));
        assert.equal(opening.subarray(0, 8).toString('hex'), '0011800001800000');
        const shown = liveStatus(opening);
        assert(shown.beep && shown.flash && shown.fan && shown.lightAlarm);
        assert.deepEqual(webActuatorUpdate({ id: 0x0200, body: opening, isLive: true }), {
            beep: true, flash: true, fan: true, relay: true, fanOrRelayOn: true, soundLightOn: true
        });
        assert.match(output, /报文长度不匹配，ID=0x8812 流水号=40 .*声明体长=1 实际体长=0/);
        assert.match(output, /报文长度不匹配，ID=0x8813 流水号=41 .*声明体长=12 实际体长=11/);
        assert.equal(replies.length, 0);
        cmd('sample light 707');
        await until(() => output.includes('事件 #1 环境报警已结束，未发出 ATD'), 'missing skipped call');
        const pendingMark = output.length;
        cmd('info');
        await until(() => output.slice(pendingMark).includes('待上报 2 条'), 'lost pending changes');
        assert.match(output, /当前无有效报警号码/);
        assert.doesNotMatch(output.slice(pendingMark), /报警标志=0x00118000/);
        assert.equal(lastReport(), opening);
        peer.write(delayedAlarmAck);
        await until(() => (output.match(/事件 #1 状态变化已确认/g) || []).length === 2,
            'missing alarm or clear ACK');
        assert.equal(lastReport().subarray(0, 8).toString('hex'), '0000000000000000');
        assert.deepEqual(webActuatorUpdate({ id: 0x0200, body: lastReport(), isLive: true }), {
            beep: false, flash: false, fan: false, relay: false, fanOrRelayOn: false, soundLightOn: false
        });
        console.log('V2.1 webpage actuator mapping and alarm clear passed');
        const activeText = '终端尾号=2201 蜂鸣器=1 闪光=1 风扇=1 报警标志=0x00118000 状态=0x01800000 UTC=' +
            opening.subarray(22, 28).toString('hex');
        const closedMark = output.length;
        cmd('info');
        await until(() => output.slice(closedMark).includes(activeText), 'missing confirmed short alarm');
        assert.match(output.slice(closedMark), /最新已确认 0x0200 流水号=\d+ 终端尾号=2201 蜂鸣器=0 闪光=0 风扇=0/);
        assert.match(output.slice(closedMark), /最近开启记录（已确认） 0x0200/);
        console.log('V2.1 delayed ACK verified, opening and clear bytes: 0011800001800000 -> 0000000000000000');
        assert.match(output, /上次号码指令未生效，报文长度不匹配，ID=0x8813/);

        // 完整帧的号码字段不合规时要回参数错误，不能代入本机允许号码。
        peer.write(Buffer.concat([packet(0x8813, 42, digits),
            packet(0x8813, 43, Buffer.from('12345678901 '))]));
        await until(() => replies.length >= 2 && output.includes('数字后的填充必须全为 0x00'),
            'missing phone command errors');
        assert.deepEqual(replies.splice(0), [[1, '002a881302'], [1, '002b881302']]);
        assert.match(output, /号码字段应为 12 字节/);
        assert.match(output, /数字后的填充必须全为 0x00/);
        let phone;
        const afterAck = onLightReport(configuredIdentity, '12345678901', () => 0x7e7d, frame => {
            assert(!phone, 'duplicate phone command for one light alarm');
            phone = frame;
        });
        afterAck(lastReport());
        assert.equal(phone, undefined);
        assert.throws(() => afterAck(Buffer.alloc(27)));
        // 平台确认本次光照报警后执行回调，下发号码由下面的模拟网络拆包交付。
        cmd('sample light 500');
        await until(() => output.includes('事件 #2 状态变化已确认') &&
            output.includes('事件 #2 等待平台下发报警号码'), 'missing wait for phone after alarm ACK');
        assert.equal(lastReport().subarray(0, 8).toString('hex'), '0011800001800000');
        afterAck(lastReport());
        afterAck(lastReport());
        assert.deepEqual(phone, packet(0x8813, 0x7e7d, Buffer.from('12345678901\0')));
        assert.throws(() => phoneCommand(identity, 0, '12345;'));
        assert.throws(() => phoneCommand(identity.subarray(1), 1, '12345678901'));
        // 重现头部丢失一个前导半字节，末尾缺失一个校验半字节，不能据此拨号。
        const plain = packet(0x8813, 0x1058, Buffer.from('12345678901\0')).toString('hex');
        const shifted = Buffer.from(plain.slice(0, 10) + plain.slice(11, -3) + '7e', 'hex');
        peer.write(shifted);
        // 同类错误日志可能被限频，info 仍须保留最近一次丢帧的原因。
        for (let i = 0; i < 12 && !output.includes('疑似 SIM 的 BCD 缺前导 0'); ++i) {
            await sleep(40);
            cmd('info');
        }
        await until(() => output.includes('疑似 SIM 的 BCD 缺前导 0'), 'missing BCD hint in info');
        const bad = Buffer.from(phone);
        bad[bad.length - 2] ^= 1;
        peer.write(Buffer.concat([bad, phone.subarray(0, 19)]));
        await sleep(260);
        assert.equal(replies.length, 0);
        assert.doesNotMatch(output, /事件 #2 模拟拨号/);
        peer.write(Buffer.concat([phone.subarray(19), packet(0x8819, 14, Buffer.from('04e2fdc8', 'hex')),
            packet(0x8819, 15, Buffer.from('00010002', 'hex'))]));
        await until(() => replies.length >= 3, 'missing command replies');
        assert.deepEqual(replies, [[1,'7e7d881300'],[25,'000e88190004e2fdc8'],[25,'000f88190104e2fdc8']]);
        const afterPhone = output.length;
        cmd('info');
        await until(() => output.slice(afterPhone).includes('已接收报警号码，尾号 8901'), 'valid phone missing');
        assert.doesNotMatch(output.slice(afterPhone), /上次号码指令未生效/);
        assert.doesNotMatch(output, /事件 #1 模拟拨号/);
        // 这块板越亮电压越低。从 900 mV 降到阈值时即报警，回升到 501 mV 后解除。
        assert.equal(alarm(), 0x118000);
        assert.equal(state(), 0x01800000);
        await until(() => output.includes('事件 #2 模拟拨号'), 'new alarm did not dial');
        cmd('sample light 501');
        await until(() => !alarm() && !state(), 'low voltage light alarm did not clear');
        afterAck(lastReport());
        phone = undefined;
        // 已缓存过合法号码，错误流水、错误消息 ID、重复旧应答均不能提前触发。
        delayedAlarmAck = undefined;
        beforeAlarmAck = packet(0x8001, 60, Buffer.from([0xff, 0xff, 2, 0, 0]));
        cmd('sample light 400');
        await until(() => delayedAlarmAck && alarm() === 0x118000 && state() === 0x01800000,
            'bright light below trip');
        const eventSerial = last;
        const ack = Buffer.from([eventSerial >> 8, eventSerial & 255, 0, 2, 0]);
        peer.write(packet(0x8001, 61, ack));
        await until(() => output.includes('事件 #3 等待本次报警 0x0200 的平台确认'), 'missing ACK gate');
        await sleep(250);
        assert.doesNotMatch(output, /事件 #3 模拟拨号/);
        ack.writeUInt16BE(0x0200, 2);
        ack[4] = 4;
        peer.write(Buffer.concat([packet(0x8001, 62, ack), delayedAlarmAck]));
        await until(() => output.includes('事件 #3 模拟拨号'), 'alarm processing ACK did not release dial');
        await sleep(200);
        afterAck(lastReport());
        assert(phone, 'new light alarm did not rearm platform phone callback');
        assert.equal((output.match(/事件 #3 模拟拨号/g) || []).length, 1);
        console.log('Light 00118000/01800000, valid number before/after ACK, stale and duplicate ACK checks passed');
        cmd('sample gas 1300\nsample alcohol 1250');
        await until(() => alarm() === 0x001d8000 && state() === 0x01800000, 'alarm mapping');
        peer.write(off);
        await until(() => replies.some(([id, body]) => id === 1 && body === '0005881200'), 'fan request ACK missing');
        await until(() => state() === 0 && alarm() === 0x001d8000, 'actual fan stop status missing');
        assert.deepEqual(replies.find(([id, body]) => id === 1 && body === '0005881200'), [1, '0005881200']);
        cmd('info');
        await until(() => output.includes('拨号=4'), 'phone was not applied');
        cmd('sample gas 100\nsample alcohol 100\nsample light 900');
        await until(() => !alarm(), 'clear');
        peer.write(packet(0x8812, 21, Buffer.from([1])));
        await until(() => state() === 0x01800000 && !alarm(), 'remote motor on');
        peer.write(packet(0x8812, 22, Buffer.from([0])));
        await until(() => !state(), 'remote motor off');
        peer.write(packet(0x8818, 11, Buffer.from([1])));
        await until(() => alarm() === 0x18004 && !state(), 'fatigue');
        peer.write(packet(0x8818, 12, Buffer.from([2])));
        await until(() => alarm() === 0x18000 && !state(), 'overtime');
        peer.write(packet(0x8818, 13, Buffer.from([0])));
        await until(() => !alarm() && !state(), 'work clear');
        cmd('sample temp -6100');
        await until(() => state() === 0x01800000 && lastReport().subarray(28).toString('hex') === 'e102fd9e', 'temperature');
        cmd('sample temp 0');
        await until(() => !alarm() && !state(), 'temperature clear');
        // 在报警线两侧反复变化，确认只生成一次联动、一次模拟拨号和一对上报。
        cmd('sample alcohol 446\nset ALCOHOL_TRIP low:430\napply');
        await until(() => output.includes('<= 430 mV，连续 3 次 >= 440 mV 解除'), 'alcohol release rule');
        const start = output.length, count = reports.length;
        cmd('sample alcohol 430');
        await until(() => alarm() === 0x98000 && state() === 0x01800000, 'alcohol trigger');
        await until(() => output.slice(start).includes('TX 0x0200') &&
            output.slice(start).includes('蜂鸣器=1 闪光=1 风扇=1'), 'missing alarm TX');
        assert.equal(lastReport().subarray(0, 8).toString('hex'), '0009800001800000');
        cmd('uppath ' + path.join(__dirname, '../../data/path.txt'));
        await until(() => output.includes('已提交上传任务'), 'upload not queued');
        for (const mv of [431, 429, 434, 430, 439]) {
            assert.equal(batches.length, 0);
            cmd('sample alcohol ' + mv);
            await sleep(350);
            assert.equal(alarm(), 0x98000);
            assert.equal(state(), 0x01800000);
        }
        assert.equal(batches.length, 0);
        cmd('sample alcohol 446');
        await until(() => !alarm() && !state() && output.slice(start).includes('酒精解除'), 'alcohol clear');
        const log = output.slice(start);
        assert.equal((log.match(/酒精触发/g) || []).length, 1);
        assert.equal((log.match(/酒精解除/g) || []).length, 1);
        assert.equal((log.match(/蜂鸣器=开 风扇=开/g) || []).length, 1);
        assert.equal((log.match(/模拟拨号，未发送 AT 指令/g) || []).length, 1);
        assert.equal(reports.length - count, 2);
        console.log('Alcohol hysteresis passed: one activation, one simulated dial, one clear');
        // 轨迹已在联动期间提交，解除后才发送批次，并等待匹配的应答。
        await until(() => withheld, 'no first history batch');
        cmd('set PLATFORM_PORT 1\napply\ndiscard');
        await until(() => output.includes('路径上传中'), 'server changed during transfer');
        await sleep(150);
        assert.deepEqual(batches.map(b => b.length), [26]);
        peer.write(withheld);
        await until(() => output.includes('路径上传已确认'), 'missing route ACK', 12000);
        assert.match(output, /丢弃 V2.1 帧，校验和错误/);
        assert.match(output, /0x8813 流水号=.*已接收报警号码/);
        assert.match(output, /0x8812 流水号=.*已接受风扇关闭请求/);
        assert.match(output, /状态变化已确认，ID=0x0200 流水号=/);
        assert.match(output, /忽略未匹配的应答/);
        assert.match(output, /已确认历史坐标 62 个点（3 批）/);
        assert.doesNotMatch(output, /91111222201|12345678901/);
        assert.equal(connections, 1);
        assert.deepEqual(batches.map(b => b.length), [26, 26, 10]);
        const points = batches.flat();
        assert.equal(points.length, 62);
        await until(() => reports.length > count + 2 && !alarm() && !state(), 'live state not refreshed after history');
        assert(reports.every(body => (body.readUInt32BE(0) & (1 << 17)) === 0));
        const rows = fs.readFileSync(path.join(__dirname, '../../data/path.txt'), 'utf8').trim().split(/\r?\n/).slice(1);
        points.forEach((p, i) => {
            const [date, time, lon, lat, alt, speed, heading, sats, km] = rows[i].split(/\s+/);
            assert.equal(p.length, 37);
            assert.equal(p.readUInt32BE(0), 0);
            assert.equal(p.readUInt32BE(4), 2);
            assert.equal(p.readUInt32BE(8), Math.floor(+lat * 1e6));
            assert.equal(p.readUInt32BE(12), Math.floor(+lon * 1e6));
            assert.equal(p.readUInt16BE(16), Math.round(+alt));
            assert.equal(p.readUInt16BE(18), Math.round(+speed * 10));
            assert.equal(p.readUInt16BE(20), +heading);
            assert.equal(p.subarray(22, 28).toString('hex'), date + '05' + time.slice(2));
            assert.equal(p.readUInt16BE(28), 0x0104);
            assert.equal(p.readUInt32BE(30), Math.round(+km * 10));
            assert.equal(p.readUInt16BE(34), 0x3101);
            assert.equal(p[36], +sats);
        });
        // 拒绝第二批时，只保留第一批的确认结果；连接不掉线，也不退回逐点上报。
        rejectBatch = batches.length + 2;
        const rejectedMark = output.length;
        cmd('uppath ' + path.join(__dirname, '../../data/path.txt'));
        await until(() => output.slice(rejectedMark).includes('路径上传失败或未获确认'), 'batch rejection not reported');
        assert.match(output.slice(rejectedMark), /0x0704 批次被平台拒绝，流水号=\d+ 结果码=3/);
        assert.match(output.slice(rejectedMark), /已确认历史坐标 26 个点（1 批）/);
        assert.deepEqual(batches.map(b => b.length), [26, 26, 10, 26, 26]);
        assert.equal(connections, 1);
        const linkMark = output.length;
        cmd('info');
        await until(() => output.slice(linkMark).includes('网络=1'), 'batch rejection marked the live session offline');

        // 故意扣住心跳应答；光照报警须在 2 秒重试前发出，迟到心跳不能确认报警。
        holdPing = true;
        await until(() => pingAck, 'missing heartbeat', 12500);
        const pingMark = output.length;
        delayedAlarmAck = undefined;
        beforeAlarmAck = pingAck;
        cmd('sample light 400');
        await until(() => delayedAlarmAck && alarm() === 0x118000, 'alarm blocked by heartbeat', 1500);
        await sleep(250);
        assert.doesNotMatch(output.slice(pingMark), /状态变化已确认|模拟拨号/);
        peer.write(delayedAlarmAck);
        await until(() => output.slice(pingMark).includes('状态变化已确认'), 'alarm ACK not applied');
        cmd('sample light 900');
        await until(() => !alarm() && !state(), 'light did not clear after heartbeat');
        console.log('Light report preempted a pending heartbeat; late heartbeat ACK ignored');

        // 复用实际 TCP 连接和终端命令分发，按下发流水号匹配通用应答。
        const accepted = hex => replies.some(([id, body]) => id === 1 && body === hex);
        assert(!output.includes('V21 TX bytes='));
        cmd('diagnostic trace');
        await until(() => output.includes('V2.1 HEX 调试已开启'), 'trace not enabled');
        const traceStart = output.length;
        const doorOn = switchCommand(configuredIdentity, 80, 'alarm', true);
        peer.write(doorOn.subarray(0, 9));
        await until(() => output.slice(traceStart).includes('V21 RX bytes=9 hex='), 'missing split RX');
        peer.write(doorOn.subarray(9));
        await until(() => accepted('0050881100') && alarm() === 0x8000 && !state(), 'remote buzzer without door feedback');
        await until(() => output.slice(traceStart).includes('V21 TX bytes='), 'missing TX trace');
        const traced = output.slice(traceStart);
        assert(traced.includes('hex=' + doorOn.subarray(0, 9).toString('hex').toUpperCase()));
        assert(traced.includes('hex=' + doorOn.subarray(9).toString('hex').toUpperCase()));
        assert.match(traced, /V21 TX bytes=\d+ hex=7E00010005[0-9A-F]+0050881100[0-9A-F]+7E/);
        assert.match(traced, /V21 TX bytes=\d+ hex=7E0200[0-9A-F]+7E/);
        cmd('diagnostic trace');
        await until(() => output.includes('V2.1 HEX 调试已关闭'), 'trace not disabled');
        const traceEnd = output.length;
        peer.write(packet(0x8811, 81, Buffer.from([2])));
        await until(() => accepted('0051881102'), 'bad alarm value not rejected');
        assert.equal(alarm(), 0x8000);
        peer.write(switchCommand(identity, 82, 'alarm', false));
        await until(() => accepted('0052881100') && !alarm() && !state(), 'remote alarm off');
        assert.doesNotMatch(output.slice(traceEnd), /V21 (RX|TX) bytes=/);
        console.log('V2.1 split RX and full TX tracing, trace off and door alarm ACK passed');
        peer.destroy();
        await until(() => connections === 2, 'missing reconnect');
        // 不退出程序，改端口和设备编号。新会话不能继承旧平台下发的号码。
        let received = Buffer.alloc(0);
        secondServer = net.createServer(socket => {
            secondPeer = socket;
            socket.on('error', () => {});
            socket.on('data', data => { received = Buffer.concat([received, data]); });
        });
        secondServer.listen(0, '127.0.0.1');
        await once(secondServer, 'listening');
        cmd('set TERMINAL_ID 111122223333\nset PLATFORM_PORT ' + secondServer.address().port + '\napply');
        await until(() => received.length > 16, 'new platform not reached');
        assert.equal(received.subarray(5, 17).toString('hex'), '091111222201111122223333');
        const mark = output.length;
        cmd('info');
        await until(() => output.slice(mark).includes('报警号码未下发'), 'old phone persisted across identities');
        assert.doesNotMatch(output.slice(mark), /终端尾号=2201|最新已确认 0x0200|最近开启记录/);
        cmd('quit');
        await until(() => processHandle.exitCode !== null, 'shutdown');
        assert.equal(processHandle.exitCode, 0);
        console.log('V2.1 integration passed, 62 route points in 3 batches verified');
    } finally {
        secondPeer?.destroy();
        secondServer?.close();
        peer?.destroy();
        if (processHandle?.exitCode === null) processHandle.kill('SIGKILL');
        server.close();
    }
}
main().catch(error => { console.error(error); process.exitCode = 1; });
