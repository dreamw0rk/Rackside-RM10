# Front screen app. `make` builds the device app; `make sim` builds a desktop tool that draws every
# screen to a picture, to check the code against the design.
LVGL_DIR ?= lvgl
BUILD ?= build
CFLAGS ?= -O2 -g
LDFLAGS ?=
JPEG_LIBS ?= -ljpeg

COMMON_CFLAGS = -std=gnu11 -I. -Isrc -I$(LVGL_DIR) -DLV_CONF_INCLUDE_SIMPLE
APP_CFLAGS = $(CFLAGS) $(COMMON_CFLAGS) -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers
LVGL_CFLAGS = $(CFLAGS) $(COMMON_CFLAGS) -w

# Sorted: find lists files in the filesystem's order, and the link order would change the binary.
LVGL_SRCS = $(sort $(shell find $(LVGL_DIR)/src -name '*.c'))
LVGL_OBJS = $(patsubst $(LVGL_DIR)/%.c,$(BUILD)/lvgl/%.o,$(LVGL_SRCS))
UI_OBJS := $(addprefix $(BUILD)/app/,ui.o screens.o setup.o hdmi.o credits.o display.o network.o lock.o access.o timezone.o setupcode.o webcode.o reset.o phone.o update.o webaccess.o btnrec.o forgot.o mlpair.o icons.o logic.o i18n.o settings.o)
DEVICE_OBJS := $(addprefix $(BUILD)/app/,main.o panel.o sources.o http.o netsetup.o webreq.o wake.o preview.o pvshm.o webreset.o btnread.o mlpin.o)

.PHONY: all sim test clean
all: $(BUILD)/rm10-screen
sim: $(BUILD)/screen-sim

$(BUILD)/rm10-screen: $(UI_OBJS) $(DEVICE_OBJS) $(LVGL_OBJS)
	$(CC) $(LDFLAGS) -o $@ $^ -ljansson $(JPEG_LIBS) -lpthread -lm

$(BUILD)/screen-sim: $(UI_OBJS) $(BUILD)/app/sim.o $(LVGL_OBJS)
	$(CC) $(LDFLAGS) -o $@ $^ -lm

$(BUILD)/app/%.o: src/%.c $(wildcard src/*.h) lv_conf.h
	@mkdir -p $(dir $@)
	$(CC) $(APP_CFLAGS) -c $< -o $@

$(BUILD)/lvgl/%.o: $(LVGL_DIR)/%.c lv_conf.h
	@mkdir -p $(dir $@)
	$(CC) $(LVGL_CFLAGS) -c $< -o $@

# The pure functions (touch and pixel mapping, text formats, PIN): no screen needed.
test: $(BUILD)/test-unit
	$(BUILD)/test-unit

$(BUILD)/test-unit: test/test_unit.c src/logic.c src/logic.h src/i18n.c src/i18n.h src/settings.c src/settings.h src/pvshm.c src/pvshm.h src/btnread.c src/btnread.h
	@mkdir -p $(dir $@)
	$(CC) $(APP_CFLAGS) -o $@ test/test_unit.c src/logic.c src/i18n.c src/settings.c src/pvshm.c src/btnread.c -lpthread

clean:
	rm -rf $(BUILD)
