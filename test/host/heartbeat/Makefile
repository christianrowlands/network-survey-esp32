# Host tests for the heartbeat flash pattern. The model reads its Kconfig
# values from -D flags here; the second binary is built with the heartbeat
# turned off (CONFIG_NS_DISPLAY_HEARTBEAT=n leaves the macro undefined).

ROOT    := ../../..
DISPLAY := $(ROOT)/firmware/components/display
BUILD   := ../build/heartbeat
BIN     := $(BUILD)/heartbeat
BIN_OFF := $(BUILD)/heartbeat_off

CC       ?= cc
SANITIZE ?= -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=all
CFLAGS   := -std=c11 -Wall -Wextra -Werror -O1 -g $(SANITIZE) -I$(DISPLAY)/include
PERIODS  := -DCONFIG_NS_DISPLAY_HEARTBEAT_ACTIVE_S=5 -DCONFIG_NS_DISPLAY_HEARTBEAT_IDLE_S=10
SRCS     := main.c $(DISPLAY)/heartbeat_model.c
DEPS     := $(SRCS) $(DISPLAY)/include/heartbeat_model.h

.PHONY: test clean

test: $(BIN) $(BIN_OFF)
	$(BIN)
	$(BIN_OFF)

$(BIN): $(DEPS)
	mkdir -p $(BUILD)
	$(CC) $(CFLAGS) $(PERIODS) -DCONFIG_NS_DISPLAY_HEARTBEAT=1 -o $@ $(SRCS)

$(BIN_OFF): $(DEPS)
	mkdir -p $(BUILD)
	$(CC) $(CFLAGS) $(PERIODS) -DHB_TEST_DISABLED -o $@ $(SRCS)

clean:
	rm -rf $(BUILD)
