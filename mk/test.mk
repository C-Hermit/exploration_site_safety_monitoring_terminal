# 本机测试复用业务代码，测试程序提供自己的 main。
.PHONY: check check-host
check:
	$(MAKE) CROSS_COMPILE= check-host

check-host: terminal $(BIN)/test_terminal $(BIN)/test_actuators
	$(BIN)/test_terminal
	$(BIN)/test_actuators
	node tests/integration/check.js $(BIN)/terminal

# 仅在本机测试中替换 ioctl，检查电机指令、数码管整帧和失败处理。
$(BIN)/test_actuators: tests/unit/test_actuators.c hal/fan.c hal/led.c hal/zlg72128.c hal/beep.c \
                      include/hal/beep.h include/uapi/beep_ioctl.h \
                      include/hal/fan.h include/hal/led.h include/hal/zlg72128.h hal/device_read.h \
                      include/uapi/dc_motor_ioctl.h include/uapi/led_ioctl.h include/uapi/zlg72128_ioctl.h Makefile mk/test.mk
	@mkdir -p $(@D)
	$(CC) -Iinclude $(CPPFLAGS) -std=gnu99 $(CFLAGS) -Dioctl=mock_ioctl $(filter %.c,$^) -o $@

UNIT_SRC := tests/unit/test_terminal.c $(sort $(wildcard tests/unit/terminal/*.c))
UNIT_OBJS := $(addprefix $(OBJ)/,$(UNIT_SRC:.c=.o))
$(UNIT_OBJS): mk/test.mk
$(UNIT_OBJS): override CPPFLAGS += -Iapp/terminal -DCONFIG_$(BOARD)
$(UNIT_OBJS): override CFLAGS += -pthread
$(BIN)/test_terminal: $(UNIT_OBJS) $(filter-out $(OBJ)/app/terminal/main.o,$(TERMINAL_OBJS)) $(HAL_LIB)
	@mkdir -p $(@D)
	$(CC) $(LDFLAGS) -o $@ $^ -pthread -lrt $(LDLIBS)
-include $(UNIT_OBJS:.o=.d)
