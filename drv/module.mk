# 从 drv/ 或任一驱动子目录进入时，共用同一份板卡配置。
include $(dir $(lastword $(MAKEFILE_LIST)))../config.mk

KBUILD = $(MAKE) -C "$(KERNELDIR)" M="$(CURDIR)" ARCH=$(ARCH) CROSS_COMPILE="$(KERNEL_CROSS_COMPILE)"

.PHONY: all modules modules_install clean
all: modules

modules:
	@test -f "$(KERNELDIR)/Makefile" && test -f "$(KERNELDIR)/include/config/auto.conf" && \
	 test -s "$(KERNELDIR)/Module.symvers" || { \
	    echo "找不到已编译的板端内核或符号表：$(KERNELDIR)" >&2; \
	    echo "请在 config.mk 设置 KERNELDIR，指向与板端匹配的完整内核构建目录。" >&2; exit 1; }
	+$(KBUILD) modules

modules_install: modules
	@test -n "$(ROOTFS)" || { echo 'ROOTFS 不能为空'; exit 1; }
	+$(KBUILD) INSTALL_MOD_PATH="$(abspath $(ROOTFS))" modules_install

clean:
	+$(KBUILD) clean
