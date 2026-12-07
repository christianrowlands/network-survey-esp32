# Host tests for the link task's soft-off steps (link_shut.c).

ROOT    := ../../..
LINK    := $(ROOT)/firmware/components/link
BUILD   := ../build/link_shut
BIN     := $(BUILD)/link_shut

CC       ?= cc
SANITIZE ?= -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=all
CFLAGS   := -std=c11 -Wall -Wextra -Werror -O1 -g $(SANITIZE) -I$(LINK)
SRCS     := main.c $(LINK)/link_shut.c

.PHONY: test clean

test: $(BIN)
	$(BIN)

$(BIN): $(SRCS) $(LINK)/link_shut.h
	mkdir -p $(BUILD)
	$(CC) $(CFLAGS) -o $@ $(SRCS)

clean:
	rm -rf $(BUILD)
