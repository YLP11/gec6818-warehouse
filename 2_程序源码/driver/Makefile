# 传感器驱动编译
# 用法: 按你的内核源码路径和工具链修改下面两行, 然后 make

# 内核源码目录(需已配置并编译过, 含 cfg_type.h)
KERNELDIR ?= /home/gec/gec6818/kernel
# 编译内核用的交叉编译器前缀(编译模块必须和内核一致)
CROSS_COMPILE ?= /home/gec/gec6818/prebuilts/gcc/linux-x86/arm/arm-eabi-4.8/bin/arm-eabi-
ARCH ?= arm

PWD := $(shell pwd)

obj-m += flame_drv.o
obj-m += smoke_drv.o
obj-m += dht11_drv.o

default:
	$(MAKE) ARCH=$(ARCH) CROSS_COMPILE=$(CROSS_COMPILE) -C $(KERNELDIR) M=$(PWD) modules

clean:
	rm -rf *.o *.order .*.cmd *.ko *.mod.c *.symvers *.tmp_versions
