# 通常只需核对交叉编译器前缀和内核目录。也可在 make 命令行覆盖。
BOARD         ?= FS6818M4
ARCH          ?= arm
CROSS_COMPILE ?= arm-linux-
ROOTFS        ?= /source/rootfs

# 默认查找同级内核目录，也可以按开发环境覆盖 KERNELDIR。
PROJECT_ROOT := $(abspath $(dir $(lastword $(MAKEFILE_LIST))))
LOCAL_KERNEL := $(PROJECT_ROOT)/../linux-3.4.39
KERNELDIR ?= $(LOCAL_KERNEL)
KERNEL_CROSS_COMPILE ?= $(CROSS_COMPILE)

ifneq ($(BOARD),FS6818M4)
ifneq ($(BOARD),FS6818B)
$(error BOARD must be FS6818M4 or FS6818B)
endif
endif
