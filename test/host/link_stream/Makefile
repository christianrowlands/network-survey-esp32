# Host tests for acked, resumable Records and the orphan policy: the numbered
# ring and its cursors, the record stream (link_stream.c), link_orphan.c and
# the clock source rules (link_time.c).
# Reads the protocol 1.1 fixtures in test/fixtures/proto.

ROOT     := ../../..
LINK     := $(ROOT)/firmware/components/link
PROTO    := $(ROOT)/firmware/components/ns_proto
FIXTURES := $(ROOT)/test/fixtures
BUILD    := ../build/link_stream
BIN      := $(BUILD)/link_stream

CC       ?= cc
SANITIZE ?= -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=all
CFLAGS   := -std=c11 -Wall -Wextra -Werror -O1 -g $(SANITIZE) -I. -I$(LINK) -I$(PROTO) -I$(PROTO)/nanopb
SRCS     := main.c ring.c stream.c sim.c orphan.c survey.c $(LINK)/link_ring.c $(LINK)/link_frame.c \
            $(LINK)/link_stream.c $(LINK)/link_orphan.c $(LINK)/link_time.c $(PROTO)/ns_board.pb.c \
            $(PROTO)/ns_proto_fit.c $(PROTO)/nanopb/pb_common.c $(PROTO)/nanopb/pb_encode.c $(PROTO)/nanopb/pb_decode.c
HDRS     := check.h $(LINK)/link_ring.h $(LINK)/link_frame.h $(LINK)/link_stream.h $(LINK)/link_orphan.h \
            $(LINK)/link_time.h $(PROTO)/ns_board.pb.h $(PROTO)/ns_proto_fit.h

.PHONY: test clean

test: $(BIN)
	$(BIN) $(FIXTURES)

$(BIN): $(SRCS) $(HDRS)
	mkdir -p $(BUILD)
	$(CC) $(CFLAGS) -o $@ $(SRCS)

clean:
	rm -rf $(BUILD)
