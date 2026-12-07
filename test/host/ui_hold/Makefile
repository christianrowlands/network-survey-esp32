# Host tests for the button press timestamps (ui_hold.h): the held time stays
# right across the 32-bit millisecond wrap.

ROOT    := ../../..
UI_IO   := $(ROOT)/firmware/components/ui_io
BUILD   := ../build/ui_hold
BIN     := $(BUILD)/ui_hold

CC       ?= cc
SANITIZE ?= -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=all
CFLAGS   := -std=c11 -Wall -Wextra -Werror -O1 -g $(SANITIZE) -I$(UI_IO)/include
SRCS     := main.c

.PHONY: test clean

test: $(BIN)
	$(BIN)

$(BIN): $(SRCS) $(UI_IO)/include/ui_hold.h
	mkdir -p $(BUILD)
	$(CC) $(CFLAGS) -o $@ $(SRCS)

clean:
	rm -rf $(BUILD)
