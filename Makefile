obj-m += tsulab_workqueue.o

KDIR ?= /lib/modules/$(shell uname -r)/build
PWD  := $(shell pwd)

all:
	$(MAKE) -C $(KDIR) M=$(PWD) modules

clean:
	$(MAKE) -C $(KDIR) M=$(PWD) clean

load:
	sudo insmod tsulab_workqueue.ko

unload:
	sudo rmmod tsulab_workqueue

log:
	sudo dmesg | tail -n 50

.PHONY: all clean load unload log