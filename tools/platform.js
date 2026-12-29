// Interactive, single-terminal lab gateway. Listens on loopback only.
'use strict';
const net = require('node:net');
const readline = require('node:readline');

const port = Number(process.argv[2] || 9090);
if (!Number.isInteger(port) || port < 1 || port > 65535) {
    console.error('用法  node tools/platform.js [端口]');
    process.exit(1);
}

let gps = -1, phone = '-', requested = 0, current = 0, previous = '';
const server = net.createServer(socket => {
    const lines = readline.createInterface({ input: socket, crlfDelay: Infinity });
    let route = null, done = false;
    socket.setTimeout(5000, () => socket.destroy());
    socket.on('error', () => lines.close());
    function finish(message) {
        done = true;
        socket.end(message + '\n');
    }
    lines.on('line', line => {
        if (done) return;
        if (route === null && line === 'PATH') {
            route = [];
            return;
        }
        if (route !== null) {
            const match = /^POINT (-?\d+\.\d{7}) (-?\d+\.\d{7})$/.exec(line);
            if (match && Math.abs(Number(match[1])) <= 180 && Math.abs(Number(match[2])) <= 90 &&
                route.length < 100000) {
                route.push(match[1] + ',' + match[2]);
                return;
            }
            if (route.length && line === 'END ' + route.length) {
                console.log('已收齐 %d 个路径点\n%s', route.length, route.join('\n'));
                return finish('OK ' + route.length);
            }
            return finish('ERROR');
        }
        const [type, ...values] = line.split(' ');
        if (type !== 'STATUS' || ![7, 13].includes(values.length) ||
            !values.every(v => /^-?\d+$/.test(v))) return finish('ERROR');

        const [incident, mask, light, alcohol, gas, beep, fan] = values.map(Number);
        current = mask ? incident : 0;
        if (previous !== line) {
            console.log('事件 %d  报警掩码 %d  光强 %d  酒精 %d  气体 %d  蜂鸣器 %d  风扇 %d',
                incident, mask, light, alcohol, gas, beep, fan);
            if (values.length === 13) console.log('启用位 有效位 甲烷 硫化氢 温度 作业秒数', ...values.slice(7));
            previous = line;
        }
        finish('OK ' + gps + ' ' + phone + ' ' + (requested === current ? requested : 0));
        requested = 0;
    });
});

const help = 'phone <号码>  下发测试号码\nfanoff <事件号>  关闭当前事件的风扇\ngps -1|0|1  设置定位状态\nhelp  帮助\nquit  退出';
server.listen(port, '127.0.0.1', () => {
    console.log('联调平台已监听 127.0.0.1:%d\n%s', port, help);
    const input = readline.createInterface({ input: process.stdin });
    input.on('line', line => {
        const args = line.trim().split(/\s+/);
        const [cmd, arg] = args;
        if (cmd === 'quit' && args.length === 1) return input.close();
        if (cmd === 'phone' && args.length === 2 && /^\+?\d{3,15}$/.test(arg)) phone = arg;
        else if (cmd === 'gps' && args.length === 2 && ['-1', '0', '1'].includes(arg)) gps = Number(arg);
        else if (cmd === 'fanoff' && args.length === 2) {
            if (!current || arg !== String(current)) return console.log('事件号不匹配或当前无报警');
            requested = current;
        } else return console.log(help);
        console.log('已设置，等待终端下一次上报');
    });
    input.on('close', () => {
        process.stdin.destroy();
        server.close();
    });
});
