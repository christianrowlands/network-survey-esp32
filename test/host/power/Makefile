# Host tests for the soft-off policy: power source, automatic off, critical
# battery, time left and the power button around deep sleep.

ROOT    := ../../..
POWER   := $(ROOT)/firmware/components/power
BUILD   := ../build/power
BIN     := $(BUILD)/power

CC       ?= cc
SANITIZE ?= -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=all
CFLAGS   := -std=c11 -Wall -Wextra -Werror -O1 -g $(SANITIZE) -I$(POWER)/include
SRCS     := main.c $(POWER)/power_policy.c

.PHONY: test clean

test: $(BIN)
	$(BIN)

$(BIN): $(SRCS) $(POWER)/include/power_policy.h
	mkdir -p $(BUILD)
	$(CC) $(CFLAGS) -o $@ $(SRCS)

clean:
	rm -rf $(BUILD)
