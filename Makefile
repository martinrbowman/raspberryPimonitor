obj-m := ssd1306_stats.o

KDIR  ?= /lib/modules/$(shell uname -r)/build
PWD   := $(shell pwd)
MOD   := ssd1306_stats

.PHONY: all clean load unload

all:
	$(MAKE) -C $(KDIR) M=$(PWD) modules

clean:
	$(MAKE) -C $(KDIR) M=$(PWD) clean

load:
	sudo insmod $(MOD).ko

unload:
	sudo rmmod $(MOD)

install: all
	sudo cp $(MOD).service /etc/systemd/system/
	sudo systemctl daemon-reload
	sudo systemctl enable --now $(MOD)
