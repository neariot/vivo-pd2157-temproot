CROSS_CC ?= aarch64-linux-gnu-gcc
HOST_CC ?= gcc
DIST_DIR := dist

EXPLOIT_DIR := exploit
EXPLOIT_SRC := \
	$(EXPLOIT_DIR)/src/run_main.c \
	$(EXPLOIT_DIR)/src/main.c \
	$(EXPLOIT_DIR)/src/util.c \
	$(EXPLOIT_DIR)/src/slide.c \
	$(EXPLOIT_DIR)/src/fops.c \
	$(EXPLOIT_DIR)/src/perf_task.c \
	$(EXPLOIT_DIR)/src/pipe.c \
	$(EXPLOIT_DIR)/src/root.c
EXPLOIT_HDRS := $(wildcard $(EXPLOIT_DIR)/src/*.h) \
	$(wildcard $(EXPLOIT_DIR)/src/kernelsnitch/*.h) \
	$(EXPLOIT_DIR)/src/targets/vivo-pd2157-9.8.1/target.h

TARGET_CPPFLAG := -DTARGET_CONFIG_H='"targets/vivo-pd2157-9.8.1/target.h"'
EXPLOIT_CFLAGS := -O2 -g0 -Wall -Wextra -I$(EXPLOIT_DIR)/src $(TARGET_CPPFLAG) -static -pthread
DEVICE_CFLAGS := -O2 -g0 -Wall -Wextra -static
HOST_CFLAGS := -O2 -g0 -Wall -Wextra

ARTIFACTS := \
	$(DIST_DIR)/gl2157r \
	$(DIST_DIR)/gl2157s \
	$(DIST_DIR)/rootsockd \
	$(DIST_DIR)/rootc \
	$(DIST_DIR)/perf_slide \
	$(DIST_DIR)/vroot

.PHONY: all device host lkm clean

all: device host

device: $(DIST_DIR)/gl2157r $(DIST_DIR)/gl2157s $(DIST_DIR)/rootsockd \
	$(DIST_DIR)/rootc $(DIST_DIR)/perf_slide

host: $(DIST_DIR)/vroot

lkm:
	bash lkm/sukisu-pd2157/build.sh

$(DIST_DIR):
	mkdir -p $@

$(DIST_DIR)/gl2157r: $(EXPLOIT_SRC) $(EXPLOIT_HDRS) | $(DIST_DIR)
	$(CROSS_CC) $(EXPLOIT_CFLAGS) -o $@ $(EXPLOIT_SRC)

$(DIST_DIR)/gl2157s: $(DIST_DIR)/gl2157r
	cp $< $@

$(DIST_DIR)/rootsockd: rootd/rootsockd.c | $(DIST_DIR)
	$(CROSS_CC) $(DEVICE_CFLAGS) -o $@ $<

$(DIST_DIR)/rootc: rootd/rootc.c | $(DIST_DIR)
	$(CROSS_CC) $(DEVICE_CFLAGS) -o $@ $<

$(DIST_DIR)/perf_slide: tools/perf_slide.c | $(DIST_DIR)
	$(CROSS_CC) $(DEVICE_CFLAGS) -o $@ $<

$(DIST_DIR)/vroot: tools/vroot.c | $(DIST_DIR)
	$(HOST_CC) $(HOST_CFLAGS) -o $@ $<

clean:
	rm -f $(ARTIFACTS)
	rmdir $(DIST_DIR) 2>/dev/null || true
