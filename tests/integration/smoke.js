// Run on a Linux development host. Only the localhost mock talks to --demo.
'use strict';
const assert = require('node:assert/strict');
const { spawn } = require('node:child_process');
const { once } = require('node:events');
const fs = require('node:fs');
const net = require('node:net');
const os = require('node:os');
const path = require('node:path');
const { setTimeout: sleep } = require('node:timers/promises');

async function until(predicate, message) {
    for (let i = 0; i < 120; ++i) {
        if (predicate()) return;
        await sleep(50);
    }
    throw new Error(message);
}

async function main() {
    const dir = fs.mkdtempSync(path.join(os.tmpdir(), 'terminal-test-'));
    const track = path.join(dir, 'route.txt');
    fs.writeFileSync(track, '100.25,35.5\n101.75,36.25\n');
    const status = [], points = [];
    let paths = 0, output = '', child, delay = false, holding = false, gps = 1, offline = false;
    const server = net.createServer(socket => {
        let input = '';
        socket.on('error', () => {});
        socket.setEncoding('utf8');
        socket.on('data', data => {
            input += data;
            let end;
            while ((end = input.indexOf('\n')) >= 0) {
                const line = input.slice(0, end);
                input = input.slice(end + 1);
                if (line.startsWith('STATUS ')) {
                    const fields = line.split(' ').slice(1).map(Number);
                    status.push(fields);
                    if (offline) {
                        socket.destroy();
                        return;
                    }
                    // Resend the old override to verify it never affects later incidents.
                    const reply = `OK ${gps} ${status.length === 1 ? '+123456789' : '-'} ${fields[0] ? 1 : 0}\n`;
                    if (delay) {
                        delay = false;
                        holding = true;
                        setTimeout(() => { holding = false; socket.end(reply); }, 1500);
                    } else {
                        socket.end(reply);
                    }
                } else if (line.startsWith('POINT ')) {
                    points.push(line);
                } else if (line === 'END 2' && paths < 2) {
                    socket.end(++paths === 1 ? 'OK 2\n' : 'OK 1\n');
                } else if (line.startsWith('END ')) {
                    socket.end('OK ' + line.slice(4) + '\n');
                }
            }
        });
    });
    try {
        server.listen(0, '127.0.0.1');
        await once(server, 'listening');
        child = spawn(process.argv[2], ['--demo']);
        const exited = once(child, 'exit');
        child.stdout.setEncoding('utf8').on('data', s => { output += s; });
        child.stderr.pipe(process.stderr);
        const command = text => child.stdin.write(text + '\n');
        command('set PLATFORM_PROTOCOL lab\nset PLATFORM_IP 127.0.0.1\nset PLATFORM_PORT ' +
                server.address().port + '\napply');
        await until(() => status.length > 0, 'missing initial status');
        assert.deepEqual(status[0], [0, 0, 900, 410, 500, 0, 0]);
        command('?\n？\nhelp\ninfo\nnext\nnext\nprev');
        await until(() => (output.match(/02 酒精: 410 mV/g) || []).length >= 3, 'lost info or manual navigation');
        assert.equal((output.match(/显示帮助/g) || []).length, 4);
        assert.match(output, /01 光强: 900 mV\s+02 酒精: 410 mV\s+03 气体\/烟雾: 500 mV/);
        assert.doesNotMatch(output, /火焰|FLAME_|sample flame/i);
        assert.match(output, /02 酒精: 410 mV\r?\n03 气体\/烟雾: 500 mV\r?\n02 酒精: 410 mV/);
        // 在已有连接上用串口配置改变阈值，不改变 500 mV 的实际模拟读数。
        command('set GAS_TRIP high:500\napply');
        await until(() => status.some(s => s[0] === 1 && s[1] === 4 && s[5] === 1 && s[6] === 0),
            'alarm, buzzer or remote fan override failed');
        command('info');
        await until(() => output.includes('拨号=4'), 'platform phone was not applied');
        command('set GAS_TRIP -\napply');
        await until(() => status.some(s => s[0] === 1 && s[1] === 0), 'alarm not cleared');
        command('sample gas 1600');
        await until(() => status.filter(s => s[0] === 2 && s[6] === 1).length >= 2,
            'fan override leaked to next incident');
        command('sample gas 500');
        await until(() => status.some(s => s[0] === 2 && !s[1]), 'second alarm not cleared');
        delay = true;
        await until(() => holding, 'delayed request not started');
        command('sample light 1200');
        await sleep(500);
        command('sample light 900');
        await until(() => status.some(s => s[0] === 3 && !s[1]), 'queued clear not sent');
        assert(status.some(s => s[0] === 3 && s[1] === 1 && s[2] === 1200 && s[5] === 1 && s[6] === 1),
            'short alarm lost while waiting for platform');
        gps = 0;
        command('sample light 1500\nsample alcohol 1500');
        await until(() => status.some(s => s[1] === 3 && s[6] === 1), 'simultaneous alarms missing');
        await sleep(150);
        const alarmMark = output.length;
        command('info');
        await until(() => output.slice(alarmMark).includes('GPS=0') && output.slice(alarmMark).includes('指示灯=2'),
            'GPS loss suppressed the alarm flash or status update');
        gps = 1;
        offline = true;
        command('sample ch4 1\nsample h2s 1\nsample temp -500');
        await until(() => status.some(s => s[1] & 8), 'missing offline report attempt');
        await sleep(150);
        const checkpoint = output.length;
        command('info');
        await until(() => output.slice(checkpoint).includes('网络=0'), 'network failure not detected');
        assert.match(output.slice(checkpoint), /其他状态：报警=1，蜂鸣器=1，风扇=1，网络=0，GPS=-1/);
        const offlineEnd = status.length;
        offline = false;
        await until(() => status.slice(offlineEnd).some(s => s.length === 13 && s[1] === 59 &&
            s[7] === 63 && s[8] === 63 && s[9] === 1 && s[10] === 1 && s[11] === -500),
            'optional detector or temperature alarm missing');
        command('uppath ' + track);
        await until(() => output.includes('路径上传已确认'), 'missing path acknowledgement');
        assert.deepEqual(points, ['POINT 100.2500000 35.5000000', 'POINT 101.7500000 36.2500000']);
        command('uppath ' + track);
        await until(() => output.includes('路径上传失败或未获确认'), 'accepted incorrect point count');
        fs.writeFileSync(track, '181,35\n');
        command('uppath ' + track);
        await until(() => (output.match(/路径上传失败或未获确认/g) || []).length === 2, 'accepted invalid longitude');
        const before = points.length;
        command('uppath');
        await until(() => (output.match(/路径上传已确认/g) || []).length === 2, 'default route failed');
        assert(points.length > before);
        command('quit');
        await until(() => child.exitCode !== null, 'shutdown timeout');
        assert.equal((await exited)[0], 0);
        console.log('terminal smoke test passed');
    } finally {
        if (child && child.exitCode === null) child.kill('SIGKILL');
        server.close();
        fs.rmSync(dir, { recursive: true, force: true });
    }
}
main().catch(err => { console.error(err); process.exitCode = 1; });
