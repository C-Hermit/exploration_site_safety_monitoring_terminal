ifeq ($(KERNELRELEASE),)
include ../module.mk
else
ccflags-y += -I$(src)/../../include
obj-m := dc_motor_driver.o
endif
