ifeq ($(KERNELRELEASE),)
include ../module.mk
else
ccflags-y += -I$(src)/../../include
obj-m := beep_driver.o
endif
