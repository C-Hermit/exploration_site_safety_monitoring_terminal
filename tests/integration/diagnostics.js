'use strict';
// 仅运行本地模拟终端。测试端口由系统分配，关闭后用来验证连接失败的日志。
const assert = require('node:assert/strict');
const net = require('node:net');
const { spawn } = require('node:child_process');
const { once } = require('node:events');
const { setTimeout: sleep } = require('node:timers/promises');

async function main() {
    const probe = net.createServer();
    probe.listen(0, '127.0.0.1');
    await once(probe, 'listening');
    const port = probe.address().port;
    await new Promise(resolve => probe.close(resolve));

    const child = spawn(process.argv[2], ['--demo']);
    const exited = once(child, 'exit');
    let text = '';
    child.stdout.setEncoding('utf8').on('data', data => { text += data; });
    child.stderr.pipe(process.stderr);
    const send = line => child.stdin.write(line + '\n');
    async function expect(pattern) {
        for (let i = 0; i < 200; ++i) {
            if (pattern.test(text)) return;
            await sleep(25);
        }
        throw new Error('missing serial output ' + pattern + '\n' + text.slice(-1500));
    }

    try {
        await expect(/光强 \[模拟\] 报警条件/);
        // 等待首轮采样，独立验证 info，不把手动翻页的输出误认为 info。
        text = '';
        send('info');
        await expect(/01 光强: 900 mV\s+02 酒精: 410 mV\s+03 气体\/烟雾: 500 mV/);
        assert.doesNotMatch(text, /lux|ppm|未标定/);
        send('set BEEP_HZ 4001');
        await expect(/BEEP_HZ 格式错误/);
        send('set BEEP_HZ 2500\napply');
        await expect(/目标频率 2500 Hz/);
        send('diagnostic beep');
        await expect(/进入试鸣/);
        send('info');
        await expect(/其他状态：报警=0，蜂鸣器=1，风扇=0，网络=0，GPS=-1/);
        await expect(/试鸣结束/);
        assert(!text.includes('[ALARM]'));
        send('net status\nnet start\nnet stop');
        await expect(/模拟模式不操作网络设备/);
        // 缺测页用 0 占位，双向翻页均可到达；GPS 未定位时经纬度页只保留页码。
        send('diagnostic adc');
        await expect(/diagnostic adc 酒精来源 \[模拟\]/);
        await expect(/酒精原值=410 酒精显示=410/);
        send('sample alcohol 430');
        await expect(/酒精原值=430 酒精显示=410/);
        await expect(/酒精原值=430 酒精显示=430/);
        send('sample alcohol err');
        await expect(/酒精 .*模拟缺测/);
        await expect(/酒精原值=-- 酒精显示=--/);
        send('next');
        await expect(/02 酒精: 0（缺省，采集失败或尚无读数）/);
        send('next');
        await expect(/03 气体\/烟雾: 500 mV/);
        text = '';
        send('next\nnext\nnext');
        await expect(/04 经度: --（GPS 未定位或坐标不可用）[\s\S]*05 纬度: --（GPS 未定位或坐标不可用）[\s\S]*01 光强: 900 mV/);
        send('sample alcohol 410');
        await expect(/酒精 .*读数恢复/);
        text = '';
        send('set LIGHT_TRIP high:9999');
        await expect(/\[ERROR\]\[配置\] LIGHT_TRIP 格式错误.*0~1800/);
        send('set ALLOWED_PHONE 99000001234\nset LIGHT_TRIP high:1000\nsample light 795\napply');
        await expect(/光强 \[模拟\] 报警条件 >= 1000 mV/);
        await sleep(450);
        send('sample light 1159');
        await expect(/\[\+\d+\.\d{3}s\]\[ALARM\]\[报警\] 事件 #1 光强触发，原值 1159 mV，条件 >= 1000 mV，显示 795 mV/);
        await expect(/\[联动\] 事件 #1 蜂鸣器=开 风扇=开/);
        await expect(/事件 #1 等待平台下发报警号码/);
        send('diagnostic beep');
        await expect(/正在报警或试鸣，未重复启动/);
        send('sample light err');
        await expect(/\[ERROR\]\[采集\] 光强 .*模拟缺测，保留已有报警/);
        await sleep(650);
        assert.equal((text.match(/模拟缺测/g) || []).length, 1);
        assert(!text.includes('光强解除'));
        send('sample light 240');
        await expect(/光强 .*读数恢复/);
        await expect(/事件 #1 光强解除，原值 240 mV/);
        await expect(/\[联动\] 事件 #1 蜂鸣器=关 风扇=关/);
        assert.equal((text.match(/光强触发/g) || []).length, 1);
        send('uppath');
        await expect(/平台未启用，无法上传/);

        send('set PLATFORM_PROTOCOL v21\nset PLATFORM_IP 127.0.0.1\nset PLATFORM_PORT ' + port +
             '\nset TERMINAL_PHONE 99000005678\nset TERMINAL_ID 212345678901\napply');
        await expect(/\[ERROR\]\[平台\] 127\.0\.0\.1:\d+ TCP 连接失败.*errno=\d+ /);
        await sleep(1600);
        assert.equal((text.match(/TCP 连接失败/g) || []).length, 1);
        send('info');
        await expect(/平台 127\.0\.0\.1:\d+ TCP 连接失败.*errno=/);
        assert.doesNotMatch(text, /99000001234|99000005678|212345678901/);
        send('quit');
        assert.equal((await exited)[0], 0);
        console.log('Serial diagnostic events, recovery, redaction and retry limits passed');
    } finally {
        if (child.exitCode === null) child.kill('SIGKILL');
    }
}
main().catch(error => { console.error(error); process.exitCode = 1; });
