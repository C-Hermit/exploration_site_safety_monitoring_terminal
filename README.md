# 勘探现场安全监控终端

适用于 FS6818M4/FS6818B 的嵌入式 Linux 教学项目，包含三路 ADC 采集、报警联动、数码管、GPS、串口操作和 V2.1 平台通信。实物使用前请检查接线、阈值和执行器行为；本项目不采集火焰。

此版本不含部署地址、个人文档、真实轨迹、运行配置或待上传的构建产物。[data/path.txt](data/path.txt) 是 62 个合成轨迹点，只用于演示或联调。

## 快速入口

- [编译和上板](#从编译到上板)
- [串口配置和联调](#串口配置和联调)
- [本机模拟](#4-模拟演示)

## 源码导航

主程序入口保留在 [app/terminal/main.c](app/terminal/main.c)。主线程调用 UI 控制台，八个工作线程负责设备、通信和上传。修改报警逻辑时，先读 [alarm.c](app/terminal/monitor/alarm.c) 的纯规则，再看 [monitor.c](app/terminal/monitor/monitor.c) 的线程编排、[inputs.c](app/terminal/monitor/inputs.c) 的 ADC 生命周期与采样、[outputs.c](app/terminal/monitor/outputs.c) 的执行器生命周期和设备操作。

| 目录 | 主要职责 |
|---|---|
| [app/terminal/core](app/terminal/core/) | [共享状态](app/terminal/core/terminal.h)、[采样快照](app/terminal/core/snapshot.h)、队列、时钟和日志 |
| [app/terminal/config](app/terminal/config/) | 参数定义、校验、命令、持久化和默认值（`options.c`、`commands.c`、`storage.c`、`defaults.h`） |
| [app/terminal/monitor](app/terminal/monitor/) | 采集、纯报警规则、车辆数据、诊断与执行器联动 |
| [app/terminal/ui](app/terminal/ui/) | 控制台输入与命令分发、LED 灯效、键盘和数码管 |
| [app/terminal/modem](app/terminal/modem/) | 4G 拨号、GNSS 控制及定位语句解析 |
| [app/terminal/platform](app/terminal/platform/) | 连接编排；`v21/` 放协议与会话，`track/` 放轨迹解析与上传，`lab.c` 放文本联调 |
| [hal](hal/) · [include/hal](include/hal/) | 用户态设备实现与头文件 |
| [drv](drv/) · [include/uapi](include/uapi/) | 内核驱动及用户态共享的 ioctl 定义。默认模块见 [清单](drv/modules.mk) |
| [tools/hardware](tools/hardware/) · [tools/platform.js](tools/platform.js) | 板端硬件单测和本机模拟平台 |
| [tests/unit](tests/unit/) · [tests/integration](tests/integration/) | 按 config、monitor、modem、platform、ui 拆分的 C 单元测试和 Node.js 集成测试 |
| [data](data/) | 合成轨迹样例 |
| [mk](mk/) | 应用、驱动、测试的构建规则。日常命令都由根目录的 Makefile 提供 |

**查找硬件代码**　[蜂鸣器驱动](drv/beep/beep_driver.c) 路径保持不变。直流电机驱动已并入 [drv/dc_motor](drv/dc_motor/)。板端硬件单测用 `make beep_test` 或 `make dc_motor_test` 单独构建。运行单测前先退出占用相同设备的程序。

## 从编译到上板

### 1. 编译

安装 ARM Linux 交叉工具链、GNU Make、tar 及板卡配套内核，在项目根目录执行：

```sh
make
```

默认目标为 FS6818M4，编译器前缀为 `arm-linux-`，内核默认查找同级的 `../linux-3.4.39`。可在 [config.mk](config.mk) 或命令行覆盖板型、`CROSS_COMPILE` 和 `KERNELDIR`。内核应已完成配置与构建，并包含配置文件、主机工具及 `Module.symvers`。只需编译终端应用时可运行 `make app`，无需构建内核驱动。

压缩包不附带厂商 4G 连接工具。需要终端的 `net start` 功能时，另行获取与板卡兼容且获授权的 `quectel-CM`，放到 `terminal` 同目录并授予执行权限。也可使用已有上网连接；本地报警和 GPS 不依赖该工具。

```text
build/FS6818M4/
├── terminal-FS6818M4.tar.gz    只需复制这一个包到板上
└── bin/
    ├── terminal                主程序
    ├── path.txt                默认历史路径
    └── drivers/
        ├── adc_driver.ko       模拟量采集
        ├── beep_driver.ko      蜂鸣器
        ├── dc_motor_driver.ko  直流电机风扇
        ├── fs6818_led.ko       仅在没有内核 LED 接口时备用
        └── key-zlg72128.ko     键盘和数码管
```

### 2. 在板上解压并检查现有驱动

把压缩包复制到开发板可写目录，在该目录执行以下命令。

```sh
mkdir -p safety
tar -xzf terminal-FS6818M4.tar.gz -C safety
cd safety
chmod +x terminal
uname -r
lsmod
ls -l /dev/adc /dev/beep /dev/dc_motor /dev/zlg72128-0 /dev/input/event*
ls -l /sys/class/leds/
```

加载前用 `uname -r` 和 `modinfo -F vermagic` 核对内核版本、配置及模块标记，以开发板实际运行的内核为准。

**风扇、三色灯和继电器是独立设备。** 本项目用 `dc_motor_driver.ko` 控制直流风扇，默认打开 `/dev/dc_motor`。板上使用 D12、D13 电机通路。按教学板说明在断电时核对拨码，避免同时选通 D16 继电器通路。两个驱动都可能申请 GPIOC30，终端不加载、不打开继电器。

### 3. 启动终端（自动加载驱动）

确认板卡接线及内核版本匹配，使用 root 在可信目录解压完整包，确保程序及其同级的 `drivers/` 不可被普通用户改写。以后每次在开发板执行：

```sh
./terminal
```

ARM Linux 交叉编译版在工作线程启动前依次检查 ADC、蜂鸣器、直流电机和键盘数码管。已加载的模块或已注册的同名 misc 设备会跳过；缺少的模块从程序旁的 `drivers/` 加载，最后执行一次 `mdev -s`。无需从程序目录启动。退出不卸载驱动，也不修改系统开机启动项。主机版和 `--demo` 不执行这些操作。

- 非 root 用户使用现有设备节点；请确保板端已挂载 `/proc` 和 `/sys`。单个驱动失败会记录日志并继续启动，不能据此认定全部设备可用。检查 `lsmod`、`/proc/misc` 和 `/proc/bus/input/devices`，确认 `i2cKEY` 对应 `event4`。
- 若检测到旧继电器驱动，将跳过加载电机驱动。确认没有其他程序占用、接线正确且无需继电器后，才可手动执行 `rmmod relay_driver` 并重新启动终端。
- 随板 M4 的 `device.c` 把三色灯注册为 `led1`、`led2`、`led3`。程序优先写 `/sys/class/leds/ledN/brightness`，由内核处理电平。存在这三项时跳过 `fs6818_led.ko`。再次申请同组 GPIO 可能报 `Device or resource busy`。程序启动时会打印实际选用的灯接口。
- 仅当三色灯的内核接口缺失、确认 500 号设备及引脚可用时，才考虑备用的 `insmod drivers/fs6818_led.ko`。必须先加载成功并在 `/proc/devices` 中看到 `500 newled`，缺少节点时才执行 `mknod /dev/led c 500 0`。资源忙时不要强制加载或手工创建节点。
- 电机模块加载后仍缺少设备，查看 `cat /proc/misc`、`cat /sys/bus/i2c/devices/2-004d/name` 和 `dmesg | tail -30`。随板内核通过 I²C 总线 2、地址 0x4D 注册 `dc_motor`，模块需匹配后才能生成节点。打开设备时还会申请 GPIOC30、GPIOC6 并写入停机值。若修复节点或接线后重新加载驱动，可在终端内输入 `apply` 重试打开。
- 旧 `terminal.conf` 中的 `FLAME_INPUT`、`FLAME_TRIP`、`RELAY_DEVICE` 和 `RELAY_VALUE` 在读取时自动忽略，其他有效配置可继续使用。旧火焰阈值不会套用到光强。新包不含个人设置，换目录时按需复制原有配置。运行 `save` 后会以新格式保存。

风扇 `/dev/dc_motor`、键盘 `/dev/input/event4`、AT `/dev/ttyUSB2` 和 GPS `/dev/ttyUSB1` 固定在 [config/defaults.h](app/terminal/config/defaults.h)。输入 `config` 可查看，不再接受 `set` 修改。旧配置中的这四项会被忽略，`save` 不再写入。若更换硬件后枚举结果不同，请核对节点后修改该头文件并重新编译。

### 已装旧版时更新数码管

只更新主程序时，先退出板端终端并备份旧的 `terminal`。将构建生成的 `display-update.tar.gz` 复制到板端部署目录；此包只替换主程序，保留已有配置、轨迹和驱动。

```sh
tar -xzf display-update.tar.gz
chmod +x terminal
./terminal
```

若还需更新板端驱动，应使用与运行内核匹配的模块，重启后可通过 `/proc/bus/input/devices` 核对 `i2cKEY` 对应的事件号。

### 4. 模拟演示

先用 `./terminal --demo` 演练。进入程序后逐条输入以下命令，每次切换状态后留出一轮采样时间。

```text
help
info
next
prev
sample gas 1600
info
sample gas 500
quit
```

模拟模式不操作板载设备或拨号，只允许连接本机测试平台。实物模式请运行 `./terminal`。

## 串口配置和联调

在板端终端程序中执行 `help` 查看命令、`config` 查看配置、`info` 查看状态。`set` 先修改草稿，`apply` 后生效，`save` 把生效项写到主程序旁边的本地 `terminal.conf`。不要提交该文件。

- **V2.1 平台：** 按现场授权配置 `PLATFORM_IP`、`PLATFORM_PORT`、`TERMINAL_PHONE` 和 `TERMINAL_ID`，然后执行 `apply`。未填齐时只做本地监测。协议不提供远端身份认证，应在受控网络中使用。
- **数码管：** `*` 前翻、`#` 后翻。01 光强、02 酒精、03 气体/烟雾以 mV 显示；04 经度、05 纬度按 0.01° 显示。未定位时，04、05 页只显示页码。
- **蜂鸣器：** 默认 4000 Hz；可以使用 `set BEEP_HZ <频率>`、`apply` 和 `diagnostic beep` 比较实物响度，范围 100～4000 Hz。传感器阈值应按现场实测设置。
- **定位：** 用 `gps status` 查看 GNSS 和 NMEA 配置，必要时用 `gps start` 开启引擎。`info` 显示有效定位及经纬度。
- **校时：** `date -u` 查询 UTC；有权限的板端终端可用 `date -u -s "YYYY-MM-DD HH:MM:SS"` 设置从可信时钟取得的 UTC。不会写入硬件 RTC。
- **轨迹：** `uppath [文件名]` 用 `0x0704` 分批发送历史点；实时报警仍走 `0x0200`。默认 62 个合成点按 26、26、10 分批。正式平台需支持该消息；应答并不保证网页生成上传记录。不要在正式平台把样例轨迹当作实际采集数据。

### 构建目录

默认构建将应用中间文件放在 `build/FS6818M4/obj/`，内核模块构建目录为 `build/FS6818M4/kmod/`。内核编译使用复制的源码，修改时请编辑 `drv/` 和 `include/uapi/`。可执行程序与驱动仍从 `bin/` 取用。主机模拟使用独立的 `build/FS6818M4-host/`。首次编译将 [示例路线](data/path.txt) 放到程序旁，后续编译保留自定义的 `bin/path.txt`。

### 其他开发命令

| 命令 | 用途 |
|---|---|
| `make help` | 显示常用目标和实际工具链、内核路径 |
| `make app` 或 `make terminal` | 仅编译终端，保留已有的默认路径 |
| `make drivers` 或 `make modules` | 编译 5 个模块并复制到 `bin/drivers/` |
| `make demo` | 在 Linux 主机编译并启动模拟终端，无需板端内核 |
| `make check` | 本机自动测试，需要 Node.js 18+ 和伪串口支持 |
| `make apps` | 编译终端和五个单项硬件测试（含电机） |
| `make clean` / `make clean-modules` | 分别清理整个 `build/` 和内核模块产物，请先备份自定义路径和保存的配置 |

单项构建后执行 `make` 可更新压缩包。其他保留入口有 `make -C drv/adc`、`make -C drv/dc_motor`、`make modules_install ROOTFS=/source/rootfs` 和 `make quectel QUECTEL=/path/to/sdk`（需另备获授权的厂商源码）。B 型板仅编译用户态时可执行 `make BOARD=FS6818B app`，其驱动需要配套内核。
