# VitaGuard Makefile
#
#   make linux     build for Linux with gcc (quick logic tests, no QNX needed)
#   make test      build + run the unit tests of the safety rules (Linux gcc)
#   make qnx       cross-compile for QNX 8.0 with qcc (source qnxsdp-env.sh first)
#   make clean     delete build/
#
# QNX target architecture: x86_64 by default (matches the QEMU image we build
# with mkqnximage on an Intel/AMD PC). For an ARM target: make qnx QNX_ARCH=aarch64le

SRCS    = src/main.c src/sensor.c src/rules.c src/decision.c src/alert.c src/dashboard.c \
          src/command.c src/supervisor.c src/log_client.c src/timing.c \
          src/stress.c src/ipc.c
LOGGER  = logger/vg_logger.c src/ipc.c
HEADERS = $(wildcard include/*.h)

WARN    = -Wall -Wextra
COMMON  = -std=gnu11 -O2 $(WARN) -Iinclude

# ---------------- Linux (gcc) ----------------
LINUX_CC     = gcc
LINUX_CFLAGS = $(COMMON) -D_GNU_SOURCE -pthread
LINUX_LIBS   = -pthread -lm
LINUX_OUT    = build/linux

# ---------------- QNX (qcc) ----------------
QNX_ARCH   ?= x86_64
QNX_CC      = qcc
QNX_CFLAGS  = -Vgcc_nto$(QNX_ARCH) $(COMMON) -D_QNX_SOURCE
QNX_LIBS    = -lm
QNX_OUT     = build/qnx-$(QNX_ARCH)

.PHONY: all linux qnx test clean

all: linux

linux: $(LINUX_OUT)/vitaguard $(LINUX_OUT)/vg_logger

$(LINUX_OUT)/vitaguard: $(SRCS) $(HEADERS)
	@mkdir -p $(LINUX_OUT)
	$(LINUX_CC) $(LINUX_CFLAGS) -o $@ $(SRCS) $(LINUX_LIBS)

$(LINUX_OUT)/vg_logger: $(LOGGER) $(HEADERS)
	@mkdir -p $(LINUX_OUT)
	$(LINUX_CC) $(LINUX_CFLAGS) -o $@ $(LOGGER)

$(LINUX_OUT)/test_decision: tests/test_decision.c src/rules.c $(HEADERS)
	@mkdir -p $(LINUX_OUT)
	$(LINUX_CC) $(LINUX_CFLAGS) -o $@ tests/test_decision.c src/rules.c

test: $(LINUX_OUT)/test_decision
	./$(LINUX_OUT)/test_decision

qnx: $(QNX_OUT)/vitaguard $(QNX_OUT)/vg_logger

$(QNX_OUT)/vitaguard: $(SRCS) $(HEADERS)
	@mkdir -p $(QNX_OUT)
	$(QNX_CC) $(QNX_CFLAGS) -o $@ $(SRCS) $(QNX_LIBS)

$(QNX_OUT)/vg_logger: $(LOGGER) $(HEADERS)
	@mkdir -p $(QNX_OUT)
	$(QNX_CC) $(QNX_CFLAGS) -o $@ $(LOGGER)

clean:
	rm -rf build
