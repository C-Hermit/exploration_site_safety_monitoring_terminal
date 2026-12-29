# Linux 3.4 会在 M 指定的目录生成中间文件。只复制 Kbuild 所需源码及共享头。
include drv/modules.mk
KMOD := $(OUT)/kmod
KMOD_SRC := drv/Makefile drv/modules.mk $(MODULES:.ko=.c) \
            $(addsuffix Makefile,$(dir $(MODULES))) $(wildcard drv/*/*.h include/uapi/*.h)
KMOD_FILES := $(addprefix $(KMOD)/,$(KMOD_SRC))
KBUILD = $(MAKE) -C "$(KERNELDIR)" M="$(abspath $(KMOD)/drv)" ARCH=$(ARCH) CROSS_COMPILE="$(KERNEL_CROSS_COMPILE)"

.PHONY: drivers modules modules_install clean-modules check-kernel
drivers: modules

check-kernel:
	@test -f "$(KERNELDIR)/Makefile" && test -f "$(KERNELDIR)/include/config/auto.conf" && \
	 test -s "$(KERNELDIR)/Module.symvers" || { echo "请在 config.mk 配置已编译的板端内核 KERNELDIR，当前为 $(KERNELDIR)"; exit 1; }
	@if grep -qs '^CONFIG_FS6818\(M4\|B\)=y' "$(KERNELDIR)/include/config/auto.conf" && \
	    ! grep -qs '^CONFIG_$(BOARD)=y' "$(KERNELDIR)/include/config/auto.conf"; then \
	    echo "内核配置与 $(BOARD) 不匹配，请检查 config.mk"; exit 1; fi

$(KMOD)/%: %
	@mkdir -p $(@D)
	@cp $< $@

modules: check-kernel $(KMOD_FILES)
	+$(KBUILD) modules
	@mkdir -p $(BIN)/drivers
	@rm -f $(BIN)/drivers/relay_driver.ko
	cp $(addprefix $(KMOD)/,$(MODULES)) $(BIN)/drivers/

modules_install: modules
	@test -n "$(ROOTFS)" || { echo 'ROOTFS 不能为空'; exit 1; }
	+$(KBUILD) INSTALL_MOD_PATH="$(abspath $(ROOTFS))" modules_install

clean-modules:
	rm -rf $(KMOD)
	rm -f $(PACKAGE) $(OUT)/terminal-update.tar.gz $(addprefix $(BIN)/drivers/,$(notdir $(MODULES)))
