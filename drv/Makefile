ifeq ($(KERNELRELEASE),)
include module.mk
else
include $(src)/modules.mk
obj-m := $(patsubst drv/%,%,$(dir $(MODULES)))
endif
