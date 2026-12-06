#pragma once
#include <Arduino.h>

// Nexus 83151cc1 (desk console v2.4.4 phantom taps — the bookshelf light
// toggling itself, homeassistant.toggle firing from the console's own
// long-lived token with nobody near the desk): makes every tap on the
// Grid tile decision visible WITHOUT needing anyone physically at the
// badge. CardApp records one entry per tile-tap outcome (accepted or
// rejected, and why) through this module; GET /touch-log (token-gated,
// the same AuthToken::requireValid() gate /cards and /ota-status already
// use) exposes the most recent entries as JSON so a ghost tap - if one
// still gets through the gate in CardApp.cpp - shows up as data instead
// of a mystery.
namespace TouchLog {

enum class Outcome : uint8_t {
    Accepted,     // passed every gate in CardApp::onTileTapped() - action/navigation ran
    Edge,         // the press started inside the panel-edge dead zone
    TooShort,     // released before the minimum press-hold time
    Debounced,    // too soon after the last accepted tap
    GestureSwipe, // the touch resolved to a page swipe, not a tap on this tile
};

// Registers GET /touch-log on UsageServer's shared listener. Call once
// from setup(), after UsageServer::begin() (same ordering OtaWorker::begin()
// and ActionWorker::begin() already follow for their own routes).
void begin();

// CardApp::gridTouchStartHandler() — the start of a brand new touch
// (LV_EVENT_PRESSED on gridArea or any tile/center cell). Records the down
// point/time that the NEXT recordOutcome() call will pair it with.
void recordDown(int16_t x, int16_t y);

// CardApp::onTileTapped() / centerTileClickedHandler() — a touch has
// resolved to an outcome. tileSlot is the 0..7 grid slot, or -1 for the
// center tile; cardId may be "" (no card, e.g. a placeholder tile or the
// center cell).
void recordOutcome(int16_t upX, int16_t upY, int8_t tileSlot, const char* cardId, Outcome outcome);

// CardApp::applyActionResult() — once ActionWorker's result for an
// Accepted tap shows up, attaches the actual target it called
// ("ha-direct:<entity_id>" / "host-action:<card_id>") to that tap's log
// entry so /touch-log shows what the tap actually did, not just that it
// was let through.
void noteActionTarget(const char* cardId, const char* target);

// Nexus b978dcc8 ("it lags just a bit"): a DRAW_MAIN_END event on the
// active screen fires every time LVGL actually repaints, screen root
// included, since a repaint always walks the full z-order stack under
// whatever area got invalidated — so this is the first point app code
// can see that something genuinely reached the draw buffer (and, given
// this panel's flush is a blocking SPI write with no DMA queueing, is
// within a couple ms of actually being on glass). Called from a stateless
// event cb registered once on the screen root in console_main.cpp's
// setup(). No-ops unless a recordDown() is still waiting on it — captures
// only the FIRST repaint after a touch-down, not every repaint after.
void noteFirstDrawIfPending();

} // namespace TouchLog
