# 入口只负责编排。板卡、工具链和内核路径统一在 config.mk 中设置。
.DEFAULT_GOAL := all
include config.mk

CC := $(CROSS_COMPILE)gcc
AR := $(CROSS_COMPILE)ar
CFLAGS ?= -O2 -Wall -Wextra
OUT := build/$(BOARD)$(if $(CROSS_COMPILE),,-host)
BIN := $(OUT)/bin
OBJ := $(OUT)/obj
PACKAGE := $(OUT)/terminal-$(BOARD).tar.gz

include mk/app.mk
include mk/drivers.mk
include mk/test.mk

.PHONY: all help clean demo quectel clean-quectel
all: terminal
ifneq ($(CROSS_COMPILE),)
all: drivers
	@tar -czf $(PACKAGE) -C $(BIN) terminal path.txt $(addprefix drivers/,$(notdir $(MODULES)))
	@tar -czf $(OUT)/display-update.tar.gz -C $(BIN) terminal
	@tar -czf $(OUT)/terminal-update.tar.gz -C $(BIN) terminal drivers/beep_driver.ko drivers/key-zlg72128.ko
	@echo "上板目录 $(BIN)/"
	@echo "上板压缩包 $(PACKAGE)"
endif

demo:
	$(MAKE) CROSS_COMPILE= terminal
	./build/$(BOARD)-host/bin/terminal --demo

QUECTEL ?= third_party/Quectel_QConnectManager_Linux_V1.6.4
quectel:
	@test -f "$(QUECTEL)/Makefile" || { echo "请用 QUECTEL=/path/to/sdk 指定获授权的厂商源码"; exit 1; }
	$(MAKE) -j1 -C "$(QUECTEL)" CROSS_COMPILE=$(CROSS_COMPILE) release

clean-quectel:
	$(MAKE) -C "$(QUECTEL)" clean

clean:
	rm -rf build

help:
	@echo 'make           编译终端和匹配的板端模块，生成 $(PACKAGE)'
	@echo 'make app       只编译终端和默认路径'
	@echo 'make drivers   编译并收集内核模块'
	@echo 'make apps      加编 tools/hardware/ 下的单项测试'
	@echo 'make demo      本机模拟运行，不访问板载设备'
	@echo 'make check     运行本机单元测试和模拟平台测试'
	@echo 'make clean     清理 build/（含自行替换的路径和配置文件）'
	@echo '编译器 $(CC)，内核目录 $(KERNELDIR)'
