# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working in this repository.

## Project overview

This is an embedded Linux safety-monitoring terminal for FS6818M4/FS6818B boards. The main application is a pthread-based C program that samples three board ADC channels (light, alcohol, gas/smoke), evaluates alarms, drives local indicators/actuators, handles GPS/4G/voice calls, and communicates with a remote platform. It also has a host demo/test mode.

The project has three hardware-facing layers:

- `app/terminal/`: application orchestration and domain logic.
- `hal/` and `include/hal/`: user-space hardware abstraction; this layer opens device nodes/sysfs and issues `ioctl`s.
- `drv/` and `include/uapi/`: Linux kernel modules and shared ioctl definitions.

The optional board-side `quectel-CM` comes from a separately obtained, authorized vendor SDK; it is not included. Do not commit vendor captures or deployment data.

## Build and test commands

Run commands from the repository root.

### Host/demo build

```sh
make CROSS_COMPILE= terminal
./build/FS6818M4-host/bin/terminal --demo
```

The shorter equivalent is:

```sh
make demo
```

Host output is under `build/FS6818M4-host/`. The demo does not access board devices or place calls; it uses simulated inputs and the local platform test behavior.

### Board build

```sh
make
```

The default target is `FS6818M4`, with `arm-linux-` as the cross-compiler prefix. Board builds also compile the kernel modules, then create the deployment archives under `build/FS6818M4/`. Check or override board/toolchain/kernel settings in `config.mk`, for example:

```sh
make BOARD=FS6818B CROSS_COMPILE=arm-linux- KERNELDIR=/path/to/linux-3.4.39
```

A board driver build requires a matching, already-configured kernel tree with `include/config/auto.conf`, `Module.symvers`, and the expected board configuration. Do not attempt to build drivers against an arbitrary host kernel.

Useful targets:

```sh
make app                 # terminal application only
make terminal            # terminal application only
make hal                # HAL static library
make apps               # terminal plus hardware test programs
make drivers             # kernel modules
make modules_install ROOTFS=/source/rootfs
make quectel QUECTEL=/path/to/sdk  # optional, separately obtained vendor tool
make clean               # remove build/
make clean-modules      # remove copied kernel-module build products
make help
```

### Tests

Run the full host suite with:

```sh
make check
```

This builds and runs the C unit test binary, actuator tests, and the Node.js integration suite. The integration suite includes console/configuration, diagnostics, smoke, and V2.1 platform checks. Node.js 18+ and pseudo-terminal support are required.

To run the C unit tests after building:

```sh
./build/FS6818M4-host/bin/test_terminal
```

To run actuator tests alone:

```sh
./build/FS6818M4-host/bin/test_actuators
```

To run the integration harness against an already-built terminal:

```sh
node tests/integration/check.js build/FS6818M4-host/bin/terminal
```

The individual integration scripts can also be run directly when their arguments are known, for example `node tests/integration/smoke.js ...` or `node tests/integration/v21.js ...`; inspect the script before invoking it because the scripts use different server/process arguments. There is no Make target for selecting one C unit-test function: the unit binary runs its grouped suites from `tests/unit/test_terminal.c`.

## Application architecture

`app/terminal/main.c` owns process startup/shutdown, signal handling, and creation of eight workers. `ui/console.c` owns the console input loop and command dispatch:

- `indicator_worker`: LED status patterns.
- `monitor_worker`: the only owner of sensor sampling and physical buzzer/fan execution.
- `panel_worker`: keypad and seven-segment display.
- `platform_worker`: chooses the configured `v21` or `lab` platform session.
- `upload_worker`: reads and uploads historical route points.
- `call_worker`: serializes AT operations for alarm dialing and GNSS control.
- `gps_worker`: parses GPS/NMEA input.
- `data_worker`: owns the `quectel-CM` data-connection child process.

The workers share one `struct terminal` protected by `terminal.lock`. `struct snapshot` is a shared, field-partitioned view, not a single-producer object: monitor owns sensor/alarm/actuator/vehicle fields; GPS owns position fields; call owns dial state; indicator owns LED state; platform owns online/confirmation fields. Keep each field to one writer and access shared fields under the mutex. `struct monitor_control` contains control intents owned by the monitor worker (fan/beeper tests, fan commands, temperature limits, work timing, ADC watch); `struct modem_state` contains AT/GPS/4G state. Keep device and network I/O outside the mutex whenever possible. Other workers submit intent or queue work; they should not directly operate the monitor-owned actuator devices.

`monitor/inputs.c` owns ADC opening/closing and sampling; `monitor/outputs.c` owns buzzer/fan opening, closing, and control. `monitor.c` composes these modules and publishes the result; it should not gain direct HAL calls. Application defaults are in `config/defaults.h`, not HAL headers. Platform configuration types and settings-to-platform conversion are declared in `platform/platform_config.h`; TCP/session transport interfaces live in `platform/network.h`.

The important data flow is:

```text
sensor/vehicle input
    -> monitor/inputs.c sampling and filtering
    -> monitor/alarm.c pure alarm rules
    -> monitor/outputs.c local actuator I/O
    -> monitor.c publishes struct snapshot
    -> platform report queue / UI / dial worker
```

`core/runtime.c` provides monotonic time, locked snapshot reads, and the bounded report queue. `core/terminal.h` is the shared-state contract; change it carefully because every worker and many tests depend on it.

## Application module boundaries

- `config/`: application defaults (`defaults.h`), configuration option metadata and validation (`options.c`), console config commands (`commands.c`), persistence (`storage.c`), and versioned publication (`settings.c`). `set` edits `draft`; `apply` validates and publishes a complete settings snapshot; `save` persists only the applied settings.
- `monitor/`: sensor source setup and sampling (`inputs.c`), pure alarm policy (`alarm.c`), vehicle-file parsing (`vehicle.c`), diagnostics, and actuator execution (`outputs.c`). Alarm policy should remain independent of device I/O and network I/O.
- `ui/`: console input and command dispatch, LED state selection, panel/keypad navigation, and display formatting. Console commands should submit requests rather than block on hardware or network operations.
- `modem/`: AT/GNSS serial behavior, NMEA parsing, alarm dialing, and 4G data process lifecycle. AT access is serialized so dialing and GNSS commands do not race on the modem port.
- `platform/`: endpoint configuration (`platform_config.h`), common TCP/session helpers (`network.h`), and platform selection. `platform/v21/` contains wire framing, protocol constants, downlink command handling, and the V2.1 session/retry loop. `platform/track/` contains route parsing and upload coordination. `lab.c` is the text-based integration platform.
- `hal/` and `drv/`: hardware boundary only. Application behavior belongs above HAL; ioctl/device implementation belongs below it.

The V2.1 session prioritizes state-transition reports, live reports, historical points, then heartbeats. Historical uploads must not overwrite an active local alarm state. Alarm confirmation and dialing are event-based: a single alarm incident should not cause repeated dialing attempts.

## Test organization

The C unit-test entry point is `tests/unit/test_terminal.c`; domain suites are in `tests/unit/terminal/` for config, monitor, modem, platform, and UI behavior. Actuator tests use mocked `ioctl` calls in `tests/unit/test_actuators.c`. Integration tests are Node.js scripts in `tests/integration/`, and `tools/platform.js`/`tools/v21-phone.js` provide platform-side development helpers.

When changing a public behavior, update the nearest domain suite and run `make check`. When changing protocol encoding, ACK/retry behavior, route parsing, or platform commands, run the full integration suite rather than only a local C test.

## Source and generated files

- Edit source under `app/`, `hal/`, `drv/`, `include/`, `tests/`, `tools/`, and `mk/`.
- `build/` and `.backup/` are ignored generated/backup content. Do not use build artifacts as source of truth.
- `terminal.conf`, `terminal.demo.conf`, and generated board packages are local/runtime data and are ignored.
- `data/path.txt` is the checked-in example route; builds copy it to the output directory only on first creation so a user-replaced output route is preserved.
- Board deployment and hardware behavior are documented in `README.md`; actual board loading has hardware/kernel prerequisites and is not covered by host tests.
