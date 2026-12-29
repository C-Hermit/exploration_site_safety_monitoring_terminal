ifeq ($(KERNELRELEASE),)
include ../module.mk
else
ccflags-y += -I$(src)/../../include
obj-m := relay_driver.o
endif
