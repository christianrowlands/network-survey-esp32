# Host tests for the status screen model, its formats and histories, and the
# distinct-address counter.
#
#   make test     the tests (part of make -C test/host)
#   make render   draws every scenario with the real display_view.c and LVGL
#                 into PNGs (not run by default: builds LVGL, about a minute
#                 the first time). RENDER_OUT picks the folder.

ROOT    := ../../..
DISPLAY := $(ROOT)/firmware/components/display
# LVGL 9.2.2: the firmware's managed copy, or the component manager's cache
# (the managed copy is removed while a board without a screen is built).
LVGL    ?= $(firstword $(wildcard $(ROOT)/firmware/managed_components/lvgl__lvgl/src) \
             $(wildcard $(HOME)/Library/Caches/Espressif/ComponentManager/*/lvgl__lvgl_9.2.2_*/src) \
             $(wildcard $(HOME)/.cache/Espressif/ComponentManager/*/lvgl__lvgl_9.2.2_*/src))/..
BUILD   := ../build/display
BIN     := $(BUILD)/display

CC       ?= cc
SANITIZE ?= -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=all
CFLAGS   := -std=c11 -Wall -Wextra -Werror -O1 -g $(SANITIZE) -I$(DISPLAY)/include -I$(DISPLAY)
MODEL    := $(DISPLAY)/display_model.c $(DISPLAY)/display_model_status.c $(DISPLAY)/display_model_pages.c \
            $(DISPLAY)/display_model_power.c $(DISPLAY)/display_format.c
SRCS     := main.c view_helpers.c test_power.c test_heard.c test_format.c fit.c scenarios.c $(MODEL) $(DISPLAY)/display_stats.c $(DISPLAY)/heard.c
HDRS     := check.h view_helpers.h fit.h scenarios.h font_metrics.h $(wildcard $(DISPLAY)/include/*.h) $(wildcard $(DISPLAY)/*.h)

.PHONY: test clean render

test: $(BIN)
	$(BIN)

$(BIN): $(SRCS) $(HDRS)
	mkdir -p $(BUILD)
	$(CC) $(CFLAGS) -o $@ $(SRCS)

# --- render target ---

RENDER_OUT ?= $(BUILD)/render
RBUILD     := $(BUILD)/render-obj
# LVGL as the firmware configures it (sdkconfig.defaults): RGB565, the four
# Montserrat sizes, the default theme; everything else at LVGL's defaults.
LV_DEFS    := -DLV_CONF_SKIP -DLV_COLOR_DEPTH=16 -DLV_FONT_MONTSERRAT_14=1 -DLV_FONT_MONTSERRAT_20=1 \
              -DLV_FONT_MONTSERRAT_28=1 -DLV_FONT_MONTSERRAT_40=1 -DLV_MEM_SIZE=262144 -DLV_USE_THEME_DEFAULT=1
LV_SRCS    := $(shell find $(LVGL)/src -name '*.c' 2>/dev/null)
LV_OBJS    := $(patsubst $(LVGL)/src/%.c,$(RBUILD)/lvgl/%.o,$(LV_SRCS))
RCFLAGS    := -std=gnu11 -O1 -g $(LV_DEFS) -I$(LVGL) -I$(DISPLAY)/include -I$(DISPLAY)

$(RBUILD)/lvgl/%.o: $(LVGL)/src/%.c
	@mkdir -p $(dir $@)
	@$(CC) -O1 -w $(LV_DEFS) -I$(LVGL) -c $< -o $@

$(RBUILD)/liblvgl.a: $(LV_OBJS)
	@rm -f $@
	@ar rcs $@ $(LV_OBJS)

$(RBUILD)/render: render.c scenarios.c $(MODEL) $(DISPLAY)/display_view.c $(HDRS) $(DISPLAY)/display_view.h $(RBUILD)/liblvgl.a
	$(CC) $(RCFLAGS) -Wall -Wextra -o $@ render.c scenarios.c $(MODEL) $(DISPLAY)/display_view.c $(RBUILD)/liblvgl.a -lz

render: $(RBUILD)/render
	@test -d $(LVGL)/src || (echo "LVGL 9.2.2 not found: build the lilygo-tdisplay-c5 firmware once, or pass LVGL=<dir>"; exit 1)
	mkdir -p $(RENDER_OUT)
	$(RBUILD)/render $(RENDER_OUT)

clean:
	rm -rf $(BUILD)
