# Host tests for link tuning: the record ring's PSRAM ladder, Records frames
# cut to whole LL PDUs (link_tune.c) and the connection interval policy
# (link_conn_policy.c).

ROOT    := ../../..
LINK    := $(ROOT)/firmware/components/link
BUILD   := ../build/link_tune
BIN     := $(BUILD)/link_tune

CC       ?= cc
SANITIZE ?= -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=all
CFLAGS   := -std=c11 -Wall -Wextra -Werror -O1 -g $(SANITIZE) -I$(LINK)
SRCS     := main.c $(LINK)/link_tune.c $(LINK)/link_conn_policy.c $(LINK)/link_frame.c
HDRS     := $(LINK)/link_tune.h $(LINK)/link_conn_policy.h $(LINK)/link_frame.h

.PHONY: test clean

test: $(BIN)
	$(BIN)

$(BIN): $(SRCS) $(HDRS)
	mkdir -p $(BUILD)
	$(CC) $(CFLAGS) -o $@ $(SRCS)

clean:
	rm -rf $(BUILD)
