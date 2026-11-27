obj-m += wwvb.o
wwvb-y := wwvb_main.o wwvb_signal.o wwvb_symbol.o wwvb_frame.o wwvb_time.o wwvb_sysfs.o

KDIR      := /lib/modules/$(shell uname -r)/build
BUILD_DIR := $(CURDIR)/build

.PHONY: all module dtbo clean

all: module dtbo

# MO= (kernel >= 6.13) puts all kbuild output for external modules in BUILD_DIR
module: | $(BUILD_DIR)
	$(MAKE) -C $(KDIR) M=$(CURDIR) MO=$(BUILD_DIR) modules

dtbo: $(BUILD_DIR)/wwvb.dtbo

$(BUILD_DIR)/wwvb.dtbo: wwvb-overlay.dts | $(BUILD_DIR)
	dtc -@ -I dts -O dtb -o $@ $<

$(BUILD_DIR):
	mkdir -p $@

clean:
	rm -rf $(BUILD_DIR)
