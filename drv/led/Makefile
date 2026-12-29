ifeq ($(KERNELRELEASE),)
include ../module.mk
else
ccflags-y += -I$(src)/../../include
obj-m := fs6818_led.o
endif
