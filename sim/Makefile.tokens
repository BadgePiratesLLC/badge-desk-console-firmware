# Native headless build of desk_console's CardApp Grid screen (Nexus 365ba2c6).
#
# Links the SAME src/Console/Apps/CardApp.cpp + src/Console/CardIcons.cpp
# translation units the esp32-s3/desk_console firmware build compiles (see
# ../platformio.ini) against the exact LVGL PlatformIO already resolved for
# that build (`lvgl/lvgl@^9.2.2` floated to 9.6.0 — see
# .pio/libdeps/desk_console/lvgl/lv_version.h; CardApp.cpp uses 9.6-only
# enum names like LV_LABEL_LONG_MODE_WRAP, so this must be the same
# checkout, not a separately-pinned 9.2.2 vendor copy). Only the
# NVS/Arduino-framework platform seam is swapped for host stand-ins — see
# README.md.
#
# Every object file lands under build/ (mirroring its source path, with a
# leading "../" folded to "_up/") rather than next to its .c/.cpp —
# LVGL_DIR points at PlatformIO's own shared libdeps checkout and
# FIRMWARE_SRCS at the real firmware tree; neither should ever get a stray
# .o written into it.
CXX = g++
CC = cc
LVGL_DIR ?= $(HOME)/Code/badge-desk-console-firmware/.pio/libdeps/desk_console/lvgl
BUILD_DIR = build
LIBPNG_CFLAGS := $(shell libpng16-config --cflags 2>/dev/null || pkg-config --cflags libpng16 2>/dev/null || pkg-config --cflags libpng 2>/dev/null)
LIBPNG_LDFLAGS := $(shell libpng16-config --ldflags 2>/dev/null || pkg-config --libs libpng16 2>/dev/null || pkg-config --libs libpng 2>/dev/null)

COMMON_FLAGS = -O2 -Wall -DLV_CONF_INCLUDE_SIMPLE -DCARDAPP_SIM_TEST_HOOKS -I . -I stubs -I $(LVGL_DIR) -I ../include $(EXTRA_FLAGS)
CXXFLAGS = -std=c++17 $(COMMON_FLAGS) $(LIBPNG_CFLAGS)
CFLAGS = -std=c11 $(COMMON_FLAGS)
LDFLAGS = $(LIBPNG_LDFLAGS)

CPP_SRCS = $(SIM_MAIN)  sim_png.cpp sim_cardstore.cpp ../src/Console/Apps/CardApp.cpp ../src/Console/CardIcons.cpp ../src/Console/TwemojiIcons.cpp ../src/Console/TwemojiIconData.cpp
C_SRCS = $(shell find $(LVGL_DIR)/src -name '*.c')

obj_for = $(BUILD_DIR)/$(subst ../,_up/,$(basename $(1))).o

CPP_OBJS = $(foreach f,$(CPP_SRCS),$(call obj_for,$(f)))
C_OBJS = $(foreach f,$(C_SRCS),$(call obj_for,$(f)))
OBJS = $(CPP_OBJS) $(C_OBJS)
TARGET = $(SIM_BIN)

# Without this, make's default goal is whichever target the $(foreach ...
# $(eval ...)) below happens to generate first (one per-file COMPILE_CPP
# rule) — plain `make` would build one lone .o and stop, not badge_sim.
SIM_MAIN ?= sim_tokens_main.cpp
SIM_BIN ?= badge_sim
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

# Headless boot-splash render (Nexus b6278d97). Separate, much smaller
# build: no LVGL at all — boot/FakeTFT.h is the only platform stand-in
# include/Console/BootSplash.h needs, so this only links boot/boot_sim_main.cpp
# and sim_png.cpp (reusing that object's existing COMPILE_CPP rule above).
BOOT_TARGET = boot_sim
BOOT_CPP_SRCS = boot/boot_sim_main.cpp sim_png.cpp
BOOT_OBJS = $(foreach f,$(BOOT_CPP_SRCS),$(call obj_for,$(f)))

$(call obj_for,boot/boot_sim_main.cpp): boot/boot_sim_main.cpp
	@mkdir -p $(dir $@)
	$(CXX) -std=c++17 -O2 -Wall -I . $(LIBPNG_CFLAGS) -c -o $@ $<

$(BOOT_TARGET): $(BOOT_OBJS)
	$(CXX) -o $@ $(BOOT_OBJS) $(LDFLAGS)

boot_screenshots: $(BOOT_TARGET)
	mkdir -p out
	./$(BOOT_TARGET)

# Same headless render, badge variant (Nexus 3f91b40a) — mirrors src/main.cpp's
# (env:esp32-s3) boot steps instead of console_main.cpp's.
BOOT_BADGE_TARGET = boot_sim_badge
BOOT_BADGE_CPP_SRCS = boot/boot_sim_badge_main.cpp sim_png.cpp
BOOT_BADGE_OBJS = $(foreach f,$(BOOT_BADGE_CPP_SRCS),$(call obj_for,$(f)))

$(call obj_for,boot/boot_sim_badge_main.cpp): boot/boot_sim_badge_main.cpp
	@mkdir -p $(dir $@)
	$(CXX) -std=c++17 -O2 -Wall -I . $(LIBPNG_CFLAGS) -c -o $@ $<

$(BOOT_BADGE_TARGET): $(BOOT_BADGE_OBJS)
	$(CXX) -o $@ $(BOOT_BADGE_OBJS) $(LDFLAGS)

boot_screenshots_badge: $(BOOT_BADGE_TARGET)
	mkdir -p out
	./$(BOOT_BADGE_TARGET)

# Native unit test for QA/OtaVersionPolicy.h's otaPickChannel() (Nexus
# 7c3ebc3c dev-channel-404 fix) — no LVGL, no ESP32 toolchain, no network;
# just the pure channel-selection logic, built against ArduinoCompat.h's
# String the same way the rest of this sim harness stubs the Arduino
# framework. `-I ../include` resolves "QA/OtaVersionPolicy.h" to the real,
# unmodified header the firmware itself compiles.
OTA_TEST_TARGET = ota_version_policy_test
OTA_TEST_CPP_SRCS = ota/ota_version_policy_test.cpp
OTA_TEST_OBJS = $(foreach f,$(OTA_TEST_CPP_SRCS),$(call obj_for,$(f)))

$(call obj_for,ota/ota_version_policy_test.cpp): ota/ota_version_policy_test.cpp
	@mkdir -p $(dir $@)
	$(CXX) -std=c++17 -O2 -Wall -I . -I ../include -c -o $@ $<

$(OTA_TEST_TARGET): $(OTA_TEST_OBJS)
	$(CXX) -o $@ $(OTA_TEST_OBJS)

# `make ota_version_policy_test` builds AND runs - matches `make screenshots`/
# `make boot_screenshots` above, not the bare `make` (build-only) default.
.PHONY: run_ota_version_policy_test
run_ota_version_policy_test: $(OTA_TEST_TARGET)
	./$(OTA_TEST_TARGET)

# Native unit test for QA/OtaSite.h - the ota.badgepirates.com "decide what to
# install" logic (Nexus d16aa296): site up / site down / wrong badge / older
# version / bad signature, path-injection, source selection. Same recipe as
# ota_version_policy_test above.
OTA_SITE_TEST_TARGET = ota_site_test
OTA_SITE_TEST_CPP_SRCS = ota/ota_site_test.cpp
OTA_SITE_TEST_OBJS = $(foreach f,$(OTA_SITE_TEST_CPP_SRCS),$(call obj_for,$(f)))

$(call obj_for,ota/ota_site_test.cpp): ota/ota_site_test.cpp ../include/QA/OtaSite.h ../include/QA/OtaVersionPolicy.h ../include/QA/StoredWifi.h
	@mkdir -p $(dir $@)
	$(CXX) -std=c++17 -O2 -Wall -Wextra -I . -I ../include -c -o $@ $<

$(OTA_SITE_TEST_TARGET): $(OTA_SITE_TEST_OBJS)
	$(CXX) -o $@ $(OTA_SITE_TEST_OBJS)

.PHONY: run_ota_site_test
run_ota_site_test: $(OTA_SITE_TEST_TARGET)
	./$(OTA_SITE_TEST_TARGET)

# Native reproduction test for Nexus 121bf49f (desk console: removed
# cards come back after a reboot). Links the REAL src/Console/CardStore.cpp
# — the exact persistence code the firmware compiles — against fake
# Arduino/Preferences/FreeRTOS stand-ins under cardstore/stubs/, distinct
# from stubs/ above (that one aliases String to std::string with no
# isEmpty() and has no Preferences mock at all — see README.md's "does
# NOT exercise real NVS persistence" caveat; this target is what closes
# that gap). Deliberately NOT wired into the shared obj_for/COMPILE_CPP
# machinery above: CardStore.cpp must never be compiled with LVGL/libpng
# on its include path, and badge_sim must never pick up these stubs.
CARDSTORE_TEST_TARGET = cardstore_persist_test
CARDSTORE_TEST_BUILD_DIR = build/cardstore_persist_test
CARDSTORE_TEST_CXXFLAGS = -std=c++17 -O2 -Wall -I cardstore/stubs -I ../include \
	-I ../.pio/libdeps/desk_console/ArduinoJson/src
CARDSTORE_TEST_NVS_FILE ?= /tmp/cardstore_persist_test_nvs.txt

$(CARDSTORE_TEST_BUILD_DIR)/test.o: cardstore/cardstore_persist_test.cpp
	@mkdir -p $(CARDSTORE_TEST_BUILD_DIR)
	$(CXX) $(CARDSTORE_TEST_CXXFLAGS) -c -o $@ $<

$(CARDSTORE_TEST_BUILD_DIR)/cardstore.o: ../src/Console/CardStore.cpp
	@mkdir -p $(CARDSTORE_TEST_BUILD_DIR)
	$(CXX) $(CARDSTORE_TEST_CXXFLAGS) -c -o $@ $<

$(CARDSTORE_TEST_TARGET): $(CARDSTORE_TEST_BUILD_DIR)/test.o $(CARDSTORE_TEST_BUILD_DIR)/cardstore.o
	$(CXX) -o $@ $^

# push, remove, reboot, GET /cards has no removed id — boot1..boot4 are
# separate process invocations (see cardstore_persist_test.cpp) on
# purpose, sharing $(CARDSTORE_TEST_NVS_FILE) as the stand-in for flash
# that actually survives the "reboot" between them. boot3/boot4 cover
# codex's PR #62 follow-up: a removal whose persist fails must still get
# flushed by a later *unchanged* poll, not silently dropped forever.
.PHONY: run_cardstore_persist_test
run_cardstore_persist_test: $(CARDSTORE_TEST_TARGET)
	rm -f $(CARDSTORE_TEST_NVS_FILE)
	CARDSTORE_TEST_NVS_FILE=$(CARDSTORE_TEST_NVS_FILE) ./$(CARDSTORE_TEST_TARGET) boot1
	CARDSTORE_TEST_NVS_FILE=$(CARDSTORE_TEST_NVS_FILE) ./$(CARDSTORE_TEST_TARGET) boot2
	CARDSTORE_TEST_NVS_FILE=$(CARDSTORE_TEST_NVS_FILE) ./$(CARDSTORE_TEST_TARGET) boot3
	CARDSTORE_TEST_NVS_FILE=$(CARDSTORE_TEST_NVS_FILE) ./$(CARDSTORE_TEST_TARGET) boot4
	rm -f $(CARDSTORE_TEST_NVS_FILE)

clean:
	rm -f $(TARGET) $(BOOT_TARGET) $(BOOT_BADGE_TARGET) $(OTA_TEST_TARGET) $(OTA_SITE_TEST_TARGET) $(CARDSTORE_TEST_TARGET)
	rm -rf $(BUILD_DIR) out $(CARDSTORE_TEST_NVS_FILE)

.PHONY: screenshots boot_screenshots boot_screenshots_badge clean
