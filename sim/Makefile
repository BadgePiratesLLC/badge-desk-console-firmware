# Headless native render of the TV Room remote (Nexus 3844dcbc).
#
# Links the SAME src/Console/RoomRemoteView.cpp + RoomRemoteCore.cpp the
# firmware build compiles, against the SAME include/lv_conf.h (16-bit colour,
# the panel's depth) and the exact LVGL PlatformIO resolved (run
# `pio run -e desk_console` once so .pio/libdeps/desk_console/lvgl exists).
# Only the platform seam (Arduino String/millis, the LCD_* palette header) is
# a host stand-in. No SDL, no window: LVGL renders into a RAM framebuffer
# that is written out as PNG.
#
#   make screenshots      # writes out/*.png (320x240, real panel size)
#
# To start clean, delete build/ and out/ by hand.
CXX = g++
CC = cc
LVGL_DIR = ../.pio/libdeps/desk_console/lvgl
BUILD_DIR = build
LIBPNG_CFLAGS := $(shell libpng16-config --cflags 2>/dev/null)
LIBPNG_LDFLAGS := $(shell libpng16-config --ldflags 2>/dev/null)

COMMON_FLAGS = -O1 -Wall -DLV_CONF_INCLUDE_SIMPLE -I stubs -I $(LVGL_DIR) -I ../include
CXXFLAGS = -std=c++17 $(COMMON_FLAGS) $(LIBPNG_CFLAGS)
CFLAGS = -std=c11 $(COMMON_FLAGS)
LDFLAGS = $(LIBPNG_LDFLAGS)

CPP_SRCS = remote_sim_main.cpp png_out.cpp sim_cardstore_stub.cpp ../src/Console/RoomRemoteView.cpp ../src/Console/RoomRemoteCore.cpp \
           ../src/Console/CardIcons.cpp ../src/Console/TwemojiIcons.cpp ../src/Console/TwemojiIconData.cpp
C_SRCS = $(shell find $(LVGL_DIR)/src -name '*.c')

obj_for = $(BUILD_DIR)/$(subst ../,_up/,$(basename $(1))).o
OBJS = $(foreach f,$(CPP_SRCS),$(call obj_for,$(f))) $(foreach f,$(C_SRCS),$(call obj_for,$(f)))
TARGET = remote_sim
.DEFAULT_GOAL := $(TARGET)

define COMPILE_CPP
$(call obj_for,$(1)): $(1)
	@mkdir -p $$(dir $$@)
	$(CXX) $(CXXFLAGS) -c -o $$@ $$<
endef
define COMPILE_C
$(call obj_for,$(1)): $(1)
	@mkdir -p $$(dir $$@)
	$(CC) $(CFLAGS) -c -o $$@ $$<
endef
$(foreach f,$(CPP_SRCS),$(eval $(call COMPILE_CPP,$(f))))
$(foreach f,$(C_SRCS),$(eval $(call COMPILE_C,$(f))))

$(TARGET): $(OBJS)
	$(CXX) $(CXXFLAGS) -o $@ $(OBJS) $(LDFLAGS)

screenshots: $(TARGET)
	mkdir -p out
	./$(TARGET) out

# Settings > Display > Home screen and the picker, drawn by the real CardApp.cpp
# and HomeScreenPickerView.cpp (stubs/Console/* stand in for the network and NVS
# modules). Its objects live under build_set/ because CARDAPP_SIM_TEST_HOOKS
# changes CardApp.h.
SET_TARGET = settings_sim
SET_CPP_SRCS = settings_sim_main.cpp png_out.cpp sim_cardstore.cpp ../src/Console/Apps/CardApp.cpp \
               ../src/Console/HomeScreenPickerView.cpp ../src/Console/RoomRemoteCore.cpp \
               ../src/Console/CardIcons.cpp ../src/Console/TwemojiIcons.cpp ../src/Console/TwemojiIconData.cpp
set_obj_for = $(BUILD_DIR)_set/$(subst ../,_up/,$(basename $(1))).o
SET_OBJS = $(foreach f,$(SET_CPP_SRCS),$(call set_obj_for,$(f))) $(foreach f,$(C_SRCS),$(call obj_for,$(f)))

define COMPILE_CPP_SET
$(call set_obj_for,$(1)): $(1)
	@mkdir -p $$(dir $$@)
	$(CXX) $(CXXFLAGS) -DCARDAPP_SIM_TEST_HOOKS -c -o $$@ $$<
endef
$(foreach f,$(SET_CPP_SRCS),$(eval $(call COMPILE_CPP_SET,$(f))))

$(SET_TARGET): $(SET_OBJS)
	$(CXX) $(CXXFLAGS) -o $@ $(SET_OBJS) $(LDFLAGS)

settings_screenshots: $(SET_TARGET)
	mkdir -p out
	./$(SET_TARGET) out

.PHONY: screenshots settings_screenshots
