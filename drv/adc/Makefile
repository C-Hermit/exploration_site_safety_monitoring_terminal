ifeq ($(KERNELRELEASE),)
include ../module.mk
else
ccflags-y += -I$(src)/../../include
obj-m := adc_driver.o
endif
