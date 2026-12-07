# Host tests for the screen controller: the button map, lit / ambient / dark
# and the power-off flow. It calls the model's wake, toast and page helpers,
# so the model sources come along.

ROOT    := ../../..
DISPLAY := $(ROOT)/firmware/components/display
BUILD   := ../build/screen_ctl
BIN     := $(BUILD)/screen_ctl

CC       ?= cc
SANITIZE ?= -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=all
CFLAGS   := -std=c11 -Wall -Wextra -Werror -O1 -g $(SANITIZE) -I$(DISPLAY)/include -I$(DISPLAY)
MODEL    := $(DISPLAY)/display_model.c $(DISPLAY)/display_model_status.c $(DISPLAY)/display_model_pages.c \
            $(DISPLAY)/display_model_power.c $(DISPLAY)/display_format.c
SRCS     := main.c rig.c test_buttons.c test_power.c $(DISPLAY)/screen_ctl.c $(MODEL)
DEPS     := $(SRCS) rig.h $(DISPLAY)/screen_ctl.h $(DISPLAY)/include/display_model.h

.PHONY: test clean

test: $(BIN)
	$(BIN)

$(BIN): $(DEPS)
	mkdir -p $(BUILD)
	$(CC) $(CFLAGS) -o $@ $(SRCS)

clean:
	rm -rf $(BUILD)
