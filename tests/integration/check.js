'use strict';
// 每次测试使用独立的可执行文件目录，避免读写用户在 make demo 中保存的配置。
const assert = require('node:assert/strict');
const fs = require('node:fs');
const os = require('node:os');
const path = require('node:path');
const { spawnSync } = require('node:child_process');

const source = path.resolve(process.argv[2]) + (process.platform === 'win32' ? '.exe' : '');
const dir = fs.mkdtempSync(path.join(os.tmpdir(), 'safety-console-'));
const exe = path.join(dir, path.basename(source));
const config = path.join(dir, 'terminal.demo.conf');
const track = path.join(dir, 'path.txt');

function commands(input) {
    const child = spawnSync(exe, ['--demo'], {
        input: input.concat('quit', '').join('\r\n'), encoding: 'utf8', timeout: 5000,
        // 旧的 shell 配置必须不再影响程序。
        env: { ...process.env, PLATFORM_IP: '192.0.2.1', TERMINAL_ID: 'invalid', PLATFORM_PORT: '0' }
    });
    assert.equal(child.status, 0, child.stderr || String(child.error));
    return child.stdout;
}

try {
    fs.copyFileSync(source, exe);
    fs.chmodSync(exe, 0o755);
    fs.copyFileSync(path.join(path.dirname(source), 'path.txt'), track);
    const initial = commands([
        'set GAS_TRIP high:1350', 'set LIGHT_TRIP low:301', 'set DISPLAY_ORDER reverse',
        'set ALLOWED_PHONE 12345678901', 'set BEEP_HZ 2500', 'save', 'apply', 'save'
    ]);
    assert.match(initial, /尚有未应用/);
    assert.match(initial, /已保存 terminal.demo.conf/);
    assert(!fs.existsSync(path.join(dir, 'terminal.conf')));
    fs.appendFileSync(config, 'RELAY_DEVICE=/dev/relay\nRELAY_VALUE=/dev/old_gpio\n');
    fs.appendFileSync(config, 'FAN_DEVICE=/dev/oldfan\nKEY_DEVICE=/dev/input/event9\nAT_DEVICE=/dev/ttyUSB8\nGPS_DEVICE=/dev/ttyUSB7\n');
    fs.appendFileSync(config, 'FLAME_INPUT=/tmp/not-used\nFLAME_TRIP=high:1210\n');
    // 加载带旧显示标定项的配置时，电压阈值和其他有效设置必须保留。
    fs.appendFileSync(config, 'LIGHT_CAL=1000:0,800:200\nALCOHOL_CAL=400:4,420:5\nGAS_CAL=0:0,1000:100\n');
    const restored = commands(['config', 'set GPS_DEVICE /dev/ttyUSB9',
        'set AT_DEVICE /dev/ttyUSB9', 'set fan_device /dev/oldfan', 'apply', 'discard', 'config']);
    assert.match(restored, /已读取 terminal.demo.conf/);
    assert.match(restored, /FAN_DEVICE = \/dev\/dc_motor/);
    assert.match(restored, /FAN_RATE = 200/);
    assert(!restored.includes('RELAY_'));
    assert.doesNotMatch(restored, /FLAME_|火焰|LIGHT_CAL|ALCOHOL_CAL|GAS_CAL/i);
    assert.match(restored, /LIGHT_TRIP = low:301/);
    assert.match(restored, /GAS_TRIP = high:1350/);
    assert.match(restored, /DISPLAY_ORDER = reverse/);
    assert.match(restored, /BEEP_HZ = 2500/);
    assert.match(restored, /KEY_DEVICE = \/dev\/input\/event4（固定）/);
    assert.match(restored, /AT_DEVICE = \/dev\/ttyUSB2（固定）/);
    assert.match(restored, /GPS_DEVICE = \/dev\/ttyUSB1（固定）/);
    for (const key of ['GPS_DEVICE', 'AT_DEVICE', 'FAN_DEVICE'])
        assert(restored.includes(key + ' 是固定硬件路径，不能通过命令修改'));
    assert.match(restored, /ALLOWED_PHONE = \*\*\*\*8901/);
    assert(!restored.includes('12345678901'));
    assert.doesNotMatch(restored, /应用失败，保留原配置/);
    assert.match(commands(['set KEY_DEVICE -', 'apply', 'save']), /不能通过命令修改/);
    assert.doesNotMatch(fs.readFileSync(config, 'utf8'), /FLAME_|LIGHT_CAL|ALCOHOL_CAL|GAS_CAL/i);
    assert.match(commands(['config']), /KEY_DEVICE = \/dev\/input\/event4（固定）/);
    assert.doesNotMatch(fs.readFileSync(config, 'utf8'), /^(FAN_DEVICE|KEY_DEVICE|AT_DEVICE|GPS_DEVICE)=/m);
    fs.appendFileSync(config, 'PLATFORM_PORT=99999\n');
    const invalid = commands(['config']);
    assert.match(invalid, /配置文件无效/);
    assert(!invalid.includes('high:1350'));
    fs.unlinkSync(config);
    const clock = commands([
        'date -u', 'date -u -s "2024-02-29 12:34:56"', 'date -u -s 2025-02-28 03:04:05',
        'date -u -s "2025-02-29 12:34:56"', 'date -u -s "2025-01-01 24:00:00"',
        'date -u -s "2025-01-01 12:34:56" --extra', 'date -u -s', 'date -u --help', 'date'
    ]);
    const shownUtc = clock.match(/^(\d{4}-\d\d-\d\d \d\d:\d\d:\d\d) UTC\r?$/m);
    assert(shownUtc, 'date -u did not show the system UTC time');
    assert(Math.abs(Date.parse(shownUtc[1].replace(' ', 'T') + 'Z') - Date.now()) < 15000);
    assert.equal((clock.match(/模拟模式不修改系统时钟/g) || []).length, 2);
    assert.equal((clock.match(/无效的 UTC 时间/g) || []).length, 4);
    assert.equal((clock.match(/用法 date -u/g) || []).length, 2);
    assert.doesNotMatch(clock, /系统 UTC 已设置/);
    console.log('Console commands, save, reload, validation and UTC clock guard passed');

    for (const test of ['diagnostics.js', 'smoke.js', 'v21.js']) {
        const result = spawnSync(process.execPath, [path.join(__dirname, test), exe],
            { stdio: 'inherit', timeout: 105000 });
        assert.equal(result.status, 0, test + ' failed');
    }
} finally {
    for (const file of [config, exe, track]) {
        if (fs.existsSync(file)) fs.unlinkSync(file);
    }
    fs.rmdirSync(dir);
}
