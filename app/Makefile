# 兼容 make -C app 和单项工具入口。
PROGRAMS := terminal $(basename $(notdir $(wildcard ../tools/hardware/*_test.c)))
.PHONY: all apps $(PROGRAMS) clean
all: apps
apps $(PROGRAMS) clean:
	$(MAKE) -C .. $@
