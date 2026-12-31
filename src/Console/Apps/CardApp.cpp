#include <ctype.h>
#include "Console/Apps/CardApp.h"
#include "Console/CardIcons.h"
#include "Console/TwemojiIcons.h"
#include "Console/ActionClient.h"
#include "Console/AuthToken.h"
#include "Console/ConsoleClock.h"
#include "Console/ConnectionStatus.h"
#include "Console/HomeAssistantClient.h"
#include "Console/FeedClient.h"
#include "Console/TouchLog.h"
#include "Console/OtaWorker.h"
#include "Console/SleepManager.h"
#include "Console/DeviceName.h"
#include "Console/DesktopStore.h"
#include "Console/DesktopView.h"
#include "Console/WiFiProvisioning.h"
#include "Console/Mdns.h"
#include "Console/AppManager.h"
#include "Console/RoomRemoteLink.h"
#include "Console/CardStore.h"
#include "Console/NumberFormat.h"
#include "QA/Menu.h" // LCD_GROUND / LCD_CELL / LCD_INK / LCD_ACCENT / LCD_OK / LCD_WARN / LCD_ERR / LCD_MUTED palette
#include <string.h>
#include <stdint.h>
#ifdef CARDAPP_SIM_TEST_HOOKS
#include <stdio.h>
#endif

// Nexus 06dd5936 STEP 2 item 1 / de310768: a Button card's id is either an
// HA entity_id (HA-direct — this badge calls HA itself) or an opaque id a
// host assigned (host-mediated — ActionClient tells the host, which
// decides what it means; this is still how the existing `homeassistant.mjs`
// host plugin's `ha-action-<entity>` ids work). The routing decision
// itself (HomeAssistantClient::isManagedEntity()) still lives where it's
// made — ActionWorker.cpp, since that's the task that actually executes
// either branch now; the UI side just hands the tap off and waits for a
// result, it no longer makes or needs to know the routing call.

namespace {

lv_color_t colorForState(CardStore::CardState s) {
    switch (s) {
        case CardStore::CardState::Ok: return LCD_OK;
        case CardStore::CardState::Warn: return LCD_WARN;
        case CardStore::CardState::Err: return LCD_ERR;
        default: return LCD_MUTED;
    }
}

// Lightbulb is the hero element of its own tile (Nexus ed8273ef item 1,
// Jared: "about the size of the 66.9 F numerals on the office tile") —
// bigger than every other icon's box. Nexus 474052c6 shrank both from
// their 3x2-grid sizes (44/30): a 3x3 tile's content height is ~56px
// (tileOuterHeight() below, minus 2*TILE_PAD) vs. the old grid's ~94px,
// and icon + value + title all still have to stack in it without
// clipping or overlapping — see fitValueText()'s matching font-size cut
// for the same reason.
lv_coord_t iconBoxSizeFor(CardStore::CardIcon icon) {
    return icon == CardStore::CardIcon::Lightbulb ? 30 : 20;
}

// Nexus 5532d64a: one "\n"-joined options string, shared by both night-
// schedule hour dropdowns (lv_dropdown_set_options() copies it, so the
// temporary String this returns is safe to use twice).
String hourOptionsString() {
    static const char* kHourLabel[24] = {
        "12 AM", "1 AM", "2 AM", "3 AM", "4 AM", "5 AM", "6 AM", "7 AM",
        "8 AM", "9 AM", "10 AM", "11 AM", "12 PM", "1 PM", "2 PM", "3 PM",
        "4 PM", "5 PM", "6 PM", "7 PM", "8 PM", "9 PM", "10 PM", "11 PM",
    };
    String out;
    for (int i = 0; i < 24; i++) {
        out += kHourLabel[i];
        if (i < 23) out += "\n";
    }
    return out;
}

// Dropdown option order for the Sleep timeout picker ("Never\n1 min\n...")
// below — index -> minutes, matches SleepManager's own valid-value set.
const uint8_t kSleepTimeoutOptions[] = {0, 1, 5, 15, 30, 60};
constexpr size_t kSleepTimeoutOptionCount = sizeof(kSleepTimeoutOptions) / sizeof(kSleepTimeoutOptions[0]);

// A card's own `color` (tile background / accent) if the host sent one,
// else `fallback` — COLOR_UNSET is the "host didn't send one" sentinel
// (CardStore.h), distinct from 0x000000, a legitimate chosen black.
lv_color_t cardColor(const CardStore::Card& card, lv_color_t fallback) {
    uint32_t rgb;
    // Nexus 799184b1: the running desktop's colour wins over the card's own.
    if (DesktopView::colorFor(DesktopStore::currentView(), card.id, rgb)) return lv_color_hex(rgb);
    return card.color == CardStore::COLOR_UNSET ? fallback : lv_color_hex(card.color);
}

// Grid rebuilds when cards change OR the running desktop changes.
uint32_t uiVersion() { return CardStore::version() + DesktopStore::viewVersion() * 65537u; }

// Nexus 799184b1: the cards the running desktop shows, in its order, as
// CardStore indices. Replaces the old sort-by-order + show-everything.
size_t visibleIndices(int* out) {
    const char* ids[CardStore::MAX_CARDS];
    int16_t ord[CardStore::MAX_CARDS];
    size_t n = CardStore::count();
    for (size_t i = 0; i < n; i++) {
        const CardStore::Card* c = CardStore::at(i);
        ids[i] = c ? c->id : "";
        ord[i] = c ? c->order : 0;
    }
    return DesktopView::arrange(DesktopStore::currentView(), ids, ord, n, out);
}

// Nexus 365ba2c6's lesson (buildPlaceholderTile() below): a tile filled
// with LCD_GROUND — the panel's own background — is pixel-identical to
// "no tile here," whether that's an empty slot or a light that's off.
// Midpoint between LCD_GROUND_HEX (0x121417) and LCD_CELL_HEX (0x1F242B),
// shared by both so an off bulb and an empty slot read as the same "dim
// but present" surface rather than inventing a second dim tone.
constexpr uint32_t DIM_TILE_FILL_HEX = 0x1A1D22;

void formatAge(char* buf, size_t len, uint32_t minutes, bool expired) {
    if (minutes == 0) {
        snprintf(buf, len, "updated <1 min ago");
    } else {
        snprintf(buf, len, "updated %lu min ago", (unsigned long)minutes);
    }
    (void)expired;
}

// "123456" -> "123 456" — the 3+3 split a person reads a 6-digit PIN as,
// not the 4-char grouping the old 32-char hex token used (Nexus 2f45b023).
void formatPairCode(char* buf, size_t len, const String& code) {
    if (code.length() != 6) {
        snprintf(buf, len, "%s", code.c_str());
        return;
    }
    snprintf(buf, len, "%.3s %.3s", code.c_str(), code.c_str() + 3);
}

void formatMMSS(char* buf, size_t len, uint32_t ms) {
    uint32_t totalSeconds = (ms + 999) / 1000; // round up: never shows 0:00 while still active
    snprintf(buf, len, "%lu:%02lu", (unsigned long)(totalSeconds / 60), (unsigned long)(totalSeconds % 60));
}

// ---------------------------------------------------------------------
// Tile text auto-fit (Nexus 365ba2c6): "KC WEATHER" clipped at both tile
// edges, "OPENAI TOKENS" clipped to "PENAI TOKEN", a raw HA sensor value
// like "7000274" ran off the tile. The grid's geometry is fixed (3
// columns x 2 rows on a 320-wide panel, same pad/gap constants buildGrid()/
// buildTile() hand to LVGL below) so the content width available to a
// tile's title or value is knowable up front, in pixels, without waiting
// on a layout pass — which is what lets this measure real text with
// measureTextWidth() instead of guessing from string length the way the
// single old tileValueFont() length check used to.
constexpr lv_coord_t PANEL_W = 320;         // desk_console's fixed landscape panel width
constexpr lv_coord_t PANEL_H = 240;         // desk_console's fixed landscape panel height

// Nexus 83151cc1 (ghost taps): the grid is edge-to-edge/full-bleed
// (Nexus 474052c6 - no header, no reserved strip), so a corner tile like
// the top-left one (bookshelf, in Kevin's report) legitimately covers the
// panel's outer pixels. EDGE_MARGIN_PX gives up a thin strip of each
// edge tile's own hit area as a dead zone instead - a touch that STARTS
// there never fires a tile action, however it got there (bezel pressure
// against the glass, a finger resting past the edge, or electrical
// noise the touch controller reads as contact right at that boundary).
// A touch that starts well inside a tile and drags to the edge is
// unaffected - this only gates where the press began.
constexpr int16_t EDGE_MARGIN_PX = 8;
// A real finger tap holds the panel for tens of ms at minimum; the
// ghost toggles reported in Nexus 83151cc1 had no minimum dwell at all -
// LVGL's own LV_EVENT_CLICKED fires on ANY press-then-release pair on the
// same object, including a single touch-controller read cycle's worth of
// noise. This doesn't have to discriminate perfectly, it just has to not
// be free.
constexpr uint32_t MIN_PRESS_HOLD_MS = 40;
// Floor between two accepted tile taps. The toggle storm's own tightest
// gap was 8s (10:02:58 on -> 10:03:06 off) - this only needs to be bigger
// than a single noisy read-and-retrigger, not anywhere near that 8s, so
// it costs nothing against a real double-tap.
constexpr uint32_t TAP_DEBOUNCE_MS = 200;

// The actual gate, independent of WHY a touch might be bogus (bezel
// pressure, I2C/electrical noise on the touch controller, or a genuine
// double-fire in the tap pipeline) - see the three constants above.
// pressStartMs == 0 means no matching LV_EVENT_PRESSED was ever recorded
// for this "tap" (shouldn't happen - fails closed as TooShort rather than
// ever defaulting to Accepted).
TouchLog::Outcome classifyTouchForGate(lv_point_t pressStart, uint32_t pressStartMs,
                                        uint32_t lastAcceptedMs, uint32_t nowMs) {
    if (pressStartMs == 0) return TouchLog::Outcome::TooShort;
    if (pressStart.x < EDGE_MARGIN_PX || pressStart.x > PANEL_W - EDGE_MARGIN_PX ||
        pressStart.y < EDGE_MARGIN_PX || pressStart.y > PANEL_H - EDGE_MARGIN_PX) {
        return TouchLog::Outcome::Edge;
    }
    if (nowMs - pressStartMs < MIN_PRESS_HOLD_MS) return TouchLog::Outcome::TooShort;
    if (lastAcceptedMs != 0 && nowMs - lastAcceptedMs < TAP_DEBOUNCE_MS) return TouchLog::Outcome::Debounced;
    return TouchLog::Outcome::Accepted;
}

constexpr lv_coord_t GRID_COLS = 3;
// Nexus 474052c6: grew from 2 to 3 rows (header dropped, center cell is
// now the clock/status tile) — tileOuterWidth()/tileContentWidth() below
// are unaffected (GRID_COLS didn't change), which is what keeps every
// width-based fit decision fitTitleText()/fitValueText() already made for
// the 3x2 grid still correct at 3x3: same column count, same per-tile
// width budget, so no title or value can clip any wider than it already
// structurally can't.
constexpr lv_coord_t GRID_ROWS = 3;
constexpr lv_coord_t GRID_GUTTER = 3;       // gridArea's pad_all / pad_row / pad_column below
constexpr lv_coord_t TILE_PAD = 3;          // each tile's own pad_all below
// Nexus 474052c6 round 2 (Jared): pad_all's 3px left the OPENAI tile's
// title sitting flush on the bottom edge once its content filled the
// tile's ~56px inner height with zero centering slack to spare — an
// explicit pad_bottom override, not a pad_all bump, keeps the width
// budget (tileContentWidth(), already self-check-verified) untouched.
// Nexus 5d594c75: 4px passed the sim's selfcheck but still read as
// touching the bottom edge on the real panel (font hinting/rounding the
// sim's native-g++ freetype-less LVGL render doesn't reproduce exactly) —
// bumped to 6px, the floor Kevin's photo asked for.
constexpr lv_coord_t TILE_BOTTOM_PAD = 6;
// Nexus b72414ab item 1: "the full bottom strip, at least 40px tall" — was
// a 14px row of 6px dots nobody could reliably hit.
constexpr lv_coord_t PAGER_STRIP_H = 40;
// Nexus 474052c6: the grid cell (0-based, row-major) the clock/status tile
// occupies — the dead center of the 3x3. buildGrid()'s per-cell loop skips
// this index when handing cards out to buildTile()/buildPlaceholderTile().
constexpr int CENTER_CELL = 4;

constexpr lv_coord_t tileOuterWidth() {
    return (PANEL_W - 2 * GRID_GUTTER - (GRID_COLS - 1) * GRID_GUTTER) / GRID_COLS;
}
constexpr lv_coord_t tileContentWidth() {
    return tileOuterWidth() - 2 * TILE_PAD;
}
// Nexus 474052c6: no header row any more (fullScreen(), minus the pager
// strip) — every row of the 3x3 grid gets an equal share of what's left.
// `pagerH` is however much the bottom strip actually reserves right now —
// 0 with a single page, PAGER_STRIP_H with 2+ (buildDots(), Nexus
// 5d594c75) — so this matches the real per-row height the grid gets in
// both cases instead of always assuming the strip is there.
constexpr lv_coord_t tileOuterHeight(lv_coord_t pagerH) {
    return (PANEL_H - pagerH - 2 * GRID_GUTTER - (GRID_ROWS - 1) * GRID_GUTTER) / GRID_ROWS;
}

// Maps a 0..7 "user slot" (buildGrid()'s card-handout order) to its grid
// cell's (col, row) — the identity mapping except it steps over
// CENTER_CELL, which never holds a card.
void cellForUserSlot(int slot, int* col, int* row) {
    int cell = slot < CENTER_CELL ? slot : slot + 1;
    *col = cell % (int)GRID_COLS;
    *row = cell / (int)GRID_COLS;
}

// LVGL 9.6 moved the old single-line lv_text_get_width(txt, len, font,
// letter_space) behind a private header with a different signature; the
// supported public measuring call is lv_text_get_size(), which also
// reports height and handles wrapping — asking it never to wrap
// (LV_COORD_MAX max width) and reading back just the width reproduces the
// old call exactly.
lv_coord_t measureTextWidth(const char* text, const lv_font_t* font) {
    lv_point_t size;
    lv_text_get_size(&size, text, font, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    return size.x;
}

// Shrinks `buf` in place, trying progressively shorter prefixes + "..."
// until one fits `availWidth` at `font` — the last-resort step in the
// shrink -> abbreviate -> ellipsize cascade (ticket: "Nothing may touch
// the tile edge"). A no-op if `buf` already fits.
void ellipsizeToFit(char* buf, size_t bufLen, const lv_font_t* font, lv_coord_t availWidth) {
    size_t full = strlen(buf);
    if (measureTextWidth(buf, font) <= availWidth) return;
    char scratch[48];
    for (size_t keep = full; keep > 0; keep--) {
        snprintf(scratch, sizeof(scratch), "%.*s...", (int)keep, buf);
        if (measureTextWidth(scratch, font) <= availWidth) {
            strncpy(buf, scratch, bufLen - 1);
            buf[bufLen - 1] = '\0';
            return;
        }
    }
    strncpy(buf, "...", bufLen - 1);
    buf[bufLen - 1] = '\0';
}

// Title: try 14px, then 12px, then 10px (Nexus 474052c6 added this last
// step — the 3x3 grid's tile width is unchanged from 3x2's, but Jared's
// redo-the-mockup requirement was explicit: "never truncate," and
// "OPENAI TOKENS" (this config's longest real title) didn't fit at 12px
// either), only ellipsizing at 10px if even that doesn't fit. Titles are
// never numeric-abbreviated — "KC WEATHER" has no shorter numeric form.
const lv_font_t* fitTitleText(char* buf, size_t bufLen, lv_coord_t availWidth) {
    if (measureTextWidth(buf, &lv_font_montserrat_14) <= availWidth) {
        return &lv_font_montserrat_14;
    }
    if (measureTextWidth(buf, &lv_font_montserrat_12) <= availWidth) {
        return &lv_font_montserrat_12;
    }
    if (measureTextWidth(buf, &lv_font_montserrat_10) <= availWidth) {
        return &lv_font_montserrat_10;
    }
    ellipsizeToFit(buf, bufLen, &lv_font_montserrat_10, availWidth);
    return &lv_font_montserrat_10;
}

// Whole-string numeric check (not strtod's usual "parsed a prefix" rule) —
// abbreviation must never fire on "24-17" or "Sun 12:00" just because they
// start with a digit. Nexus 7570e7e5: also accepts correctly grouped commas
// ("12,345,678") — the host now sends token counts that way, and 2.6.1's
// strtod-based version rejected them, so a too-wide count was ellipsized
// ("12,345,6...") instead of shortened.
bool parseWholeNumber(const char* s, double* out) {
    return NumberFormat::parseWholeNumber(s, out);
}

// "7000274" -> "7.0M", "3818" -> "3.8k", "9999999999" -> "10.0B" — one
// decimal place. Thresholds are the ROUNDED boundaries so 999,999 reads
// "1.0M", not "1000.0k".
void abbreviateNumber(char* buf, size_t len, double v) {
    double av = v < 0 ? -v : v;
    const char* sign = v < 0 ? "-" : "";
    if (av >= 999950000.0) snprintf(buf, len, "%s%.1fB", sign, av / 1000000000.0);
    else if (av >= 999950.0) snprintf(buf, len, "%s%.1fM", sign, av / 1000000.0);
    else if (av >= 1000.0) snprintf(buf, len, "%s%.1fk", sign, av / 1000.0);
    else snprintf(buf, len, "%s%.0f", sign, av);
}

// How the unit label beside a tile's value is drawn.
enum class UnitMode { Normal, Small, Hidden };

// Value cascade: try the one value font size that still fits the 3x3
// tile's height budget (Nexus 474052c6 — the 3x2 grid's old 28/22/14
// cascade had vertical room for the two bigger sizes; a 3x3 tile's
// icon+value+title stack doesn't, regardless of whether a given value's
// WIDTH would have fit at 28 or 22).
//
// Nexus 7570e7e5 (Kevin: "so I can see what the real count is"): for a value
// that is purely a number, the FULL number with commas wins. Make room
// first: shrink the unit ("tok") to 10 px, then drop it from the tile (the
// Detail page and the title still carry it). Only if the full number still
// does not fit is it shortened to 12.3M / 9.9B (one tap shows the full
// number on the Detail page). A number is never ellipsized. A value that is
// not a number ("24-17", "Sun 12:00", "L 10-13") keeps the old behaviour:
// full unit, ellipsis only as the very last resort.
//
// `unit`/`unitIsPrefixed` describe the label sharing the row. A "$" prefix is
// always drawn at 14 px and counted in the budget. Returns the font and
// writes how to draw the unit into *unitMode.
const lv_font_t* fitValueText(char* buf, size_t bufLen, const char* unit, bool unitIsPrefixed,
                              UnitMode* unitMode) {
    const lv_font_t* const smallest = &lv_font_montserrat_14;
    const lv_coord_t contentW = tileContentWidth();
    const bool hasSuffix = unit[0] && !unitIsPrefixed;
    const lv_coord_t unitW14 = unit[0] ? measureTextWidth(unit, smallest) + 4 : 0;
    const lv_coord_t unitW10 = hasSuffix ? measureTextWidth(unit, &lv_font_montserrat_10) + 4 : 0;
    *unitMode = UnitMode::Normal;

    lv_coord_t availWidth = contentW - unitW14;
    if (availWidth < 1) availWidth = 1;
    if (measureTextWidth(buf, smallest) <= availWidth) return smallest;

    double num;
    if (parseWholeNumber(buf, &num)) {
        // 1. Full number, unit made smaller, then gone.
        if (hasSuffix && measureTextWidth(buf, smallest) <= contentW - unitW10) {
            *unitMode = UnitMode::Small;
            return smallest;
        }
        if (hasSuffix && measureTextWidth(buf, smallest) <= contentW) {
            *unitMode = UnitMode::Hidden;
            return smallest;
        }
        // 2. Short form (12.3M), same unit ladder.
        char abbr[24];
        abbreviateNumber(abbr, sizeof(abbr), num);
        strncpy(buf, abbr, bufLen - 1);
        buf[bufLen - 1] = '\0';
        if (measureTextWidth(buf, smallest) <= availWidth) return smallest;
        if (hasSuffix && measureTextWidth(buf, smallest) <= contentW - unitW10) {
            *unitMode = UnitMode::Small;
            return smallest;
        }
        if (hasSuffix) {
            *unitMode = UnitMode::Hidden;
            return smallest; // a 12.3M-style short form always fits the bare tile width
        }
    }

    ellipsizeToFit(buf, bufLen, smallest, availWidth);
    return smallest;
}

// Every plugin's `unit` is a short measurement suffix ("F", "%") except
// the one currency case — "$" reads as a prefix in English ("$0.01", not
// "0.01$", Nexus 365ba2c6 / Jared's six-tile photo).
bool unitIsPrefix(const char* unit) {
    return unit[0] == '$' && unit[1] == '\0';
}

// Detail page value font (Nexus 7570e7e5): the largest size whose rendered
// width fits the body (PANEL_W minus 8 px of padding each side).
const lv_font_t* fitDetailFont(const char* text) {
    const lv_coord_t avail = PANEL_W - 16;
    const lv_font_t* const ladder[] = {
        &lv_font_montserrat_48, &lv_font_montserrat_28, &lv_font_montserrat_22, &lv_font_montserrat_14,
    };
    for (const lv_font_t* f : ladder) {
        if (measureTextWidth(text, f) <= avail) return f;
    }
    return &lv_font_montserrat_14;
}

// Mockup captions/titles are all-caps as a style choice, not a wire
// contract — rather than asking every host plugin to send pre-capitalized
// strings, the badge just renders them that way. ASCII-only on purpose:
// CardSchema.md's fixed-width char buffers are plain char, not wide/UTF-8
// aware, same as the rest of this file's string handling.
void toUpperAscii(char* buf, size_t len) {
    for (size_t i = 0; i < len && buf[i]; i++) {
        if (buf[i] >= 'a' && buf[i] <= 'z') buf[i] -= ('a' - 'A');
    }
}

} // namespace

void CardApp::onEnter(lv_obj_t* parent) {
    root = parent;
    lv_obj_set_style_bg_color(root, LCD_GROUND, 0);
    lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);
    mode = Mode::Grid;
    detailIndex = -1;
    detailCardId[0] = '\0';
    currentPage = 0;
    lastActivityMs = millis();
    gestureSuppressesTap = false;
    pairingReturnsToSettings = false;
    lastSeenVersion = 0xFFFFFFFF; // force buildGrid() below to actually build
    showGrid();
}

void CardApp::onExit() {
    root = nullptr;
    gridContainer = nullptr;
    timeLabel = nullptr;
    connDot = nullptr;
    connWordLabel = nullptr;
    connDetailOverlay = nullptr;
    updateBadgeLabel = nullptr;
    updateRowLabel = nullptr;
    updateRowBtn = nullptr;
    updateRowBtnLabel = nullptr;
    for (Tile& t : tiles) {
        t.owner = nullptr;
        t.cardIndex = -1;
        t.container = nullptr;
        t.iconObj = nullptr;
        t.feedbackUntilMs = 0;
        t.pending = false;
        t.pendingSinceMs = 0;
    }
    detailContainer = nullptr;
    detailHeaderBar = nullptr;
    detailTitle = detailValue = detailSubtitle = detailAge = detailPos = nullptr;
    detailChart = nullptr;
    detailChartSeries = nullptr;
    detailActionBtn = nullptr;
    detailActionStatus = nullptr;
    detailActionPendingCardId[0] = '\0';
    pairingContainer = nullptr;
    pairCodeLabel = nullptr;
    pairStatusLabel = nullptr;
    confirmOverlay = nullptr;
    pairingReturnsToSettings = false;
    settingsContainer = nullptr;
    sleepContainer = nullptr;
    sleepModeDropdown = nullptr;
    sleepBrightnessSlider = nullptr;
    sleepBrightnessValueLabel = nullptr;
    sleepTimeoutSection = nullptr;
    sleepTimeoutDropdown = nullptr;
    sleepNightSection = nullptr;
    sleepNightStartDropdown = nullptr;
    sleepNightEndDropdown = nullptr;
}

// ---------------------------------------------------------------------
// Grid
// ---------------------------------------------------------------------

void CardApp::showGrid() {
    if (!root) return;
    mode = Mode::Grid;
    lv_obj_clean(root);
    detailContainer = nullptr;
    pairingContainer = nullptr;
    pairCodeLabel = nullptr;
    pairStatusLabel = nullptr;
    confirmOverlay = nullptr;
    settingsContainer = nullptr;
    sleepContainer = nullptr;
    gridContainer = nullptr;
    timeLabel = nullptr;
    connDot = nullptr;
    connWordLabel = nullptr;
    connDetailOverlay = nullptr;
    updateBadgeLabel = nullptr;
    updateRowLabel = nullptr;
    updateRowBtn = nullptr;
    updateRowBtnLabel = nullptr;
    gestureSuppressesTap = false;
    lastSeenVersion = 0xFFFFFFFF; // force buildGrid() to rebuild against the fresh parent
    noteActivity();
    buildGrid();
}

void CardApp::buildGrid() {
    if (!root) return;

    gridContainer = lv_obj_create(root);
    lv_obj_set_size(gridContainer, lv_pct(100), lv_pct(100));
    lv_obj_set_flex_flow(gridContainer, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_all(gridContainer, 0, 0);
    lv_obj_set_style_bg_color(gridContainer, LCD_GROUND, 0);
    lv_obj_set_style_bg_opa(gridContainer, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(gridContainer, 0, 0);
    lv_obj_set_style_radius(gridContainer, 0, 0);
    lv_obj_set_style_shadow_width(gridContainer, 0, 0);
    lv_obj_clear_flag(gridContainer, LV_OBJ_FLAG_SCROLLABLE);

    int order[CardStore::MAX_CARDS];
    size_t n = visibleIndices(order);

    size_t pageCount = (n + TILES_PER_PAGE - 1) / TILES_PER_PAGE;
    if (currentPage >= (int)pageCount) currentPage = (int)pageCount - 1;
    if (currentPage < 0) currentPage = 0;

    // 3 fr columns x 3 fr rows (Nexus 474052c6, was 2 rows under a header
    // bar that's now gone) — a real LVGL grid, not hand-placed pixel
    // offsets. That's deliberate: the 2.2.0/2.2.2 bug class this ticket
    // calls out ("nothing overlaps or clips") came from manual coordinate
    // math; letting the grid engine size+gap the cells makes overlap
    // structurally impossible regardless of rounding.
    static int32_t colDsc[] = { LV_GRID_FR(1), LV_GRID_FR(1), LV_GRID_FR(1), LV_GRID_TEMPLATE_LAST };
    static int32_t rowDsc[] = { LV_GRID_FR(1), LV_GRID_FR(1), LV_GRID_FR(1), LV_GRID_TEMPLATE_LAST };

    lv_obj_t* gridArea = lv_obj_create(gridContainer);
    lv_obj_set_width(gridArea, lv_pct(100));
    lv_obj_set_flex_grow(gridArea, 1);
    lv_obj_set_layout(gridArea, LV_LAYOUT_GRID);
    lv_obj_set_grid_dsc_array(gridArea, colDsc, rowDsc);
    lv_obj_set_style_pad_all(gridArea, GRID_GUTTER, 0);
    lv_obj_set_style_pad_column(gridArea, GRID_GUTTER, 0);
    lv_obj_set_style_pad_row(gridArea, GRID_GUTTER, 0);
    lv_obj_set_style_bg_opa(gridArea, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(gridArea, 0, 0);
    lv_obj_set_style_radius(gridArea, 0, 0);
    lv_obj_set_style_shadow_width(gridArea, 0, 0);
    lv_obj_clear_flag(gridArea, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(gridArea, gridGestureHandler, LV_EVENT_GESTURE, this);
    lv_obj_add_flag(gridArea, LV_OBJ_FLAG_CLICKABLE); // so a press starting on empty grid padding still resets the flag below
    lv_obj_add_event_cb(gridArea, gridTouchStartHandler, LV_EVENT_PRESSED, this);

    // buildTile()/buildPlaceholderTile() map `slot` (0..7) to its grid
    // cell via cellForUserSlot(), which already steps over CENTER_CELL —
    // this loop only ever hands out the 8 non-center cells.
    size_t pageStart = (size_t)currentPage * TILES_PER_PAGE;
    for (size_t slot = 0; slot < TILES_PER_PAGE; slot++) {
        size_t i = pageStart + slot;
        const CardStore::Card* card = nullptr;
        int idx = -1;
        if (i < n) {
            idx = order[i];
            card = CardStore::at(idx);
        }
        if (card) {
            buildTile(gridArea, (int)slot, idx, *card);
        } else {
            tiles[slot] = Tile{};
            buildPlaceholderTile(gridArea, (int)slot);
        }
    }
    buildCenterTile(gridArea, CENTER_CELL % (int)GRID_COLS, CENTER_CELL / (int)GRID_COLS);

    buildDots(gridContainer, pageCount, (size_t)currentPage);

    lastSeenVersion = uiVersion();
    refreshGridStyles();
}

// Nexus 474052c6: the center cell of the 3x3 grid, replacing the header
// bar's clock + connection indicator + Pair/gear button all at once (Kevin:
// "I liked the 3x3" — dropping the header to fit it meant those three
// needed a new, single home). Reuses the exact same member widgets
// (timeLabel/connDot/connWordLabel) the old header built, so
// refreshHeaderStyles() — unchanged — keeps repainting them every tick
// without caring whether they live in a header row or a grid cell.
// updateBadgeLabel has no home here (no room for a fourth element in a
// tile this small); it stays null, which refreshHeaderStyles()'s existing
// null guard already treats as "nothing to paint" — the same
// Check-for-update/Update-now control is still one tap away, inside
// Settings/showConnDetail().
void CardApp::buildCenterTile(lv_obj_t* gridArea, int col, int row) {
    lv_obj_t* t = lv_obj_create(gridArea);
    lv_obj_set_grid_cell(t, LV_GRID_ALIGN_STRETCH, col, 1, LV_GRID_ALIGN_STRETCH, row, 1);
    lv_obj_set_flex_flow(t, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(t, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_all(t, TILE_PAD, 0);
    lv_obj_set_style_pad_bottom(t, TILE_BOTTOM_PAD, 0);
    lv_obj_set_style_pad_row(t, 3, 0);
    lv_obj_set_style_bg_color(t, LCD_CELL, 0);
    lv_obj_set_style_bg_opa(t, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(t, 0, 0);
    // Pressed feedback, same visual language buildTile() uses for card
    // tiles — this is a tappable control (Pairing or Settings), not static
    // chrome, and should read as one.
    lv_obj_set_style_border_color(t, LCD_INK, LV_STATE_PRESSED);
    lv_obj_set_style_border_width(t, 3, LV_STATE_PRESSED);
    lv_obj_set_style_radius(t, 10, 0);
    lv_obj_set_style_shadow_width(t, 0, 0);
    lv_obj_clear_flag(t, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(t, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(t, centerTileClickedHandler, LV_EVENT_CLICKED, this);
    lv_obj_add_event_cb(t, gridTouchStartHandler, LV_EVENT_PRESSED, this);

    // Nexus 7175f3fc item 4's clock, now the hero of its own tile rather
    // than a left-aligned header label — ConsoleClock::formatTime() itself
    // returns "--:--" before NTP has synced — this never guesses at a
    // fallback time.
    timeLabel = lv_label_create(t);
    lv_obj_clear_flag(timeLabel, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_text_color(timeLabel, LCD_INK, 0);
    lv_obj_set_style_text_font(timeLabel, &lv_font_montserrat_22, 0);

    // Nexus 7175f3fc item 5's connection dot + word, directly below the
    // clock — still its own tap target (connIndicatorClickedHandler opens
    // the host/last-push/token-age popup, unchanged), nested inside the
    // tile's own CLICKABLE area rather than a header sibling. LVGL CLICKED
    // events don't bubble to a parent unless LV_OBJ_FLAG_EVENT_BUBBLE is
    // set (it isn't, on either), so a tap here never also fires the outer
    // tile's centerTileClickedHandler — same "innermost clickable wins"
    // split the header's row-of-siblings used to give for free.
    lv_obj_t* statusRow = lv_obj_create(t);
    lv_obj_set_size(statusRow, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(statusRow, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(statusRow, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_all(statusRow, 2, 0);
    lv_obj_set_style_pad_column(statusRow, 4, 0);
    lv_obj_set_style_bg_opa(statusRow, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(statusRow, 0, 0);
    lv_obj_set_style_radius(statusRow, 0, 0);
    lv_obj_set_style_shadow_width(statusRow, 0, 0);
    lv_obj_clear_flag(statusRow, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(statusRow, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(statusRow, connIndicatorClickedHandler, LV_EVENT_CLICKED, this);

    connDot = lv_obj_create(statusRow);
    lv_obj_clear_flag(connDot, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(connDot, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(connDot, 8, 8);
    lv_obj_set_style_radius(connDot, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_border_width(connDot, 0, 0);
    lv_obj_set_style_shadow_width(connDot, 0, 0);

    connWordLabel = lv_label_create(statusRow);
    lv_obj_clear_flag(connWordLabel, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_text_font(connWordLabel, &lv_font_montserrat_12, 0);

    updateBadgeLabel = nullptr;
    refreshHeaderStyles(); // paint real time/color/word immediately, not next tick
}

void CardApp::buildPlaceholderTile(lv_obj_t* gridArea, int slot) {
    int col, row;
    cellForUserSlot(slot, &col, &row);
    lv_obj_t* t = lv_obj_create(gridArea);
    lv_obj_set_grid_cell(t, LV_GRID_ALIGN_STRETCH, col, 1, LV_GRID_ALIGN_STRETCH, row, 1);
    // Nexus 365ba2c6: the old 0x1A1E24 fill plus a 30%-opacity LCD_MUTED
    // border read, in person and in photos, as a bright glowing outline
    // around an otherwise-empty hole — Kevin: "the 4 empty outlined tiles
    // look broken". QA (Carla) caught the overcorrection: setting the fill
    // to LCD_GROUND itself with no border made a placeholder pixel-identical
    // to the panel background, i.e. invisible, which reproduces the
    // original "mostly empty margin" complaint through a different
    // mechanism. PLACEHOLDER_FILL below is the midpoint between
    // LCD_GROUND_HEX (0x121417) and LCD_CELL_HEX (0x1F242B) — matches the
    // visible dim gray squares in the approved mockup
    // (desk-console-mockups-v2/02_home_grid_page2.png) to the pixel. The
    // border is kept, but dim and thin rather than LCD_MUTED-bright, so it
    // reads as a faint edge, not a glow.
    lv_obj_set_style_bg_color(t, lv_color_hex(DIM_TILE_FILL_HEX), 0);
    lv_obj_set_style_bg_opa(t, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(t, LCD_CELL, 0);
    lv_obj_set_style_border_width(t, 1, 0);
    lv_obj_set_style_border_opa(t, LV_OPA_60, 0);
    lv_obj_set_style_radius(t, 10, 0);
    lv_obj_set_style_shadow_width(t, 0, 0);
    lv_obj_clear_flag(t, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(t, LV_OBJ_FLAG_SCROLLABLE);
}

void CardApp::buildTile(lv_obj_t* gridArea, int slot, int cardIndex, const CardStore::Card& card) {
    int col, row;
    cellForUserSlot(slot, &col, &row);

    Tile& tile = tiles[slot];
    tile.owner = this;
    tile.cardIndex = cardIndex;
    strncpy(tile.id, card.id, CardStore::Card::ID_LEN - 1);
    tile.id[CardStore::Card::ID_LEN - 1] = '\0';
    tile.icon = card.icon;
    tile.type = card.type;
    tile.feedbackUntilMs = 0;
    tile.pending = false;
    tile.pendingSinceMs = 0;

    // Nexus ed8273ef item 1: a lightbulb tile shows state by IMAGE only —
    // lit bulb + warm tile when on, dim bulb + dark tile when off, label
    // and nothing else (no ON/OFF/TAP value text). Only takes this path
    // once the Twemoji bitmap data actually exists (TwemojiIcons::has()) so
    // a build run before tools/gen_twemoji_icons.py still renders the old
    // vector icon + value text instead of an icon-less blank tile.
    bool bulbTile = card.icon == CardStore::CardIcon::Lightbulb && TwemojiIcons::has(card.icon);
    bool lightOn = card.state == CardStore::CardState::Ok;

    lv_obj_t* t = lv_obj_create(gridArea);
    tile.container = t;
    lv_obj_set_grid_cell(t, LV_GRID_ALIGN_STRETCH, col, 1, LV_GRID_ALIGN_STRETCH, row, 1);
    lv_obj_set_flex_flow(t, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(t, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_all(t, TILE_PAD, 0);
    lv_obj_set_style_pad_bottom(t, TILE_BOTTOM_PAD, 0);
    lv_obj_set_style_pad_row(t, 1, 0);
    // Nexus 5d594c75 (Kevin's hardware photo): an off bulb's tile used to
    // fill with LCD_GROUND — the same color as the panel behind it — so
    // ACCENT/BOOKSHELF/OFFICE TEMP drew as floating text with no tile at
    // all. DIM_TILE_FILL_HEX (see above) is visible against LCD_GROUND
    // while still reading as "off," same language buildPlaceholderTile()
    // already uses for an empty slot.
    lv_color_t tileBg = bulbTile ? (lightOn ? LCD_WARM : lv_color_hex(DIM_TILE_FILL_HEX)) : cardColor(card, LCD_CELL);
    lv_obj_set_style_bg_color(t, tileBg, 0);
    lv_obj_set_style_bg_opa(t, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(t, 0, 0);
    // Pressed feedback (every tile, tactile) and success/fail feedback
    // (button tiles only, set directly by runButtonAction()) both just
    // drive this same border — one visual language for "something
    // happened here."
    lv_obj_set_style_border_color(t, LCD_INK, LV_STATE_PRESSED);
    lv_obj_set_style_border_width(t, 3, LV_STATE_PRESSED);
    lv_obj_set_style_radius(t, 10, 0);
    lv_obj_set_style_shadow_width(t, 0, 0);
    lv_obj_clear_flag(t, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(t, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(t, tileClickedHandler, LV_EVENT_CLICKED, &tile);
    lv_obj_add_event_cb(t, gridTouchStartHandler, LV_EVENT_PRESSED, this);

    tile.iconObj = TwemojiIcons::has(card.icon)
        ? TwemojiIcons::create(t, card.icon, lightOn, iconBoxSizeFor(card.icon))
        : CardIcons::create(t, card.icon, LCD_INK, tileBg, 30);

#ifdef CARDAPP_SIM_TEST_HOOKS
    // Nexus 474052c6 round 2 self-check (Jared: "add that check to the
    // self-check") — tallies the same stacked content height the flex
    // column below actually lays out, in font-metric terms rather than a
    // post-layout readback, matching the width check's style.
    lv_coord_t selfCheckIconH = (lv_coord_t)iconBoxSizeFor(card.icon);
    lv_coord_t selfCheckValueRowH = 0;
#endif

    // Lightbulb tiles skip the value row entirely — the bulb image IS the
    // state, no "ON"/"OFF"/"TAP" text (Nexus ed8273ef item 1, revising
    // ba0be49a's text-based version).
    if (!bulbTile) {
        lv_obj_t* valueRow = lv_obj_create(t);
        lv_obj_set_size(valueRow, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
        lv_obj_set_flex_flow(valueRow, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(valueRow, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
        lv_obj_set_style_bg_opa(valueRow, LV_OPA_TRANSP, 0);
        lv_obj_set_style_border_width(valueRow, 0, 0);
        lv_obj_set_style_pad_all(valueRow, 0, 0);
        lv_obj_set_style_pad_column(valueRow, 1, 0);
        lv_obj_clear_flag(valueRow, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(valueRow, LV_OBJ_FLAG_SCROLLABLE);

        // "0.01$" reads wrong for a currency unit — "$" is the one unit this
        // schema uses that's a prefix in English, not a suffix (Nexus 365ba2c6
        // / Jared's six-tile photo: "0.01$" should be "$0.01"). Build whichever
        // order up front so the auto-fit cascade below measures the real
        // on-screen string, unit included.
        bool prefixUnit = card.unit[0] && unitIsPrefix(card.unit);
        lv_obj_t* prefixLabel = nullptr;
        if (prefixUnit) {
            prefixLabel = lv_label_create(valueRow);
            lv_obj_set_style_text_color(prefixLabel, LCD_INK, 0);
            lv_obj_set_style_text_font(prefixLabel, &lv_font_montserrat_14, 0);
            lv_label_set_text(prefixLabel, card.unit);
        }

        lv_obj_t* valueLabel = lv_label_create(valueRow);
        lv_obj_set_style_text_color(valueLabel, LCD_INK, 0);
        char valueBuf[CardStore::Card::VALUE_LEN];
        strncpy(valueBuf, card.value, sizeof(valueBuf) - 1);
        valueBuf[sizeof(valueBuf) - 1] = '\0';
        UnitMode unitMode = UnitMode::Normal;
        const lv_font_t* valueFont = fitValueText(valueBuf, sizeof(valueBuf), card.unit, prefixUnit, &unitMode);
        lv_obj_set_style_text_font(valueLabel, valueFont, 0);
        lv_label_set_text(valueLabel, valueBuf);

        if (card.unit[0] && !prefixUnit && unitMode != UnitMode::Hidden) {
            lv_obj_t* unitLabel = lv_label_create(valueRow);
            lv_obj_set_style_text_color(unitLabel, LCD_INK, 0);
            lv_obj_set_style_text_font(unitLabel,
                unitMode == UnitMode::Small ? &lv_font_montserrat_10 : &lv_font_montserrat_14, 0);
            lv_label_set_text(unitLabel, card.unit);
            // Nexus 7570e7e5: gap between number and unit ("999 tok").
            if (card.unit[1] && isalpha((unsigned char)card.unit[0])) lv_obj_set_style_pad_left(unitLabel, 3, 0);
        }

#ifdef CARDAPP_SIM_TEST_HOOKS
        selfCheckValueRowH = lv_font_get_line_height(valueFont);
        if (card.unit[0]) {
            lv_coord_t unitLineH = lv_font_get_line_height(&lv_font_montserrat_14);
            if (unitLineH > selfCheckValueRowH) selfCheckValueRowH = unitLineH;
        }
#endif
    }

    lv_obj_t* titleLabel = lv_label_create(t);
    lv_obj_set_style_text_color(titleLabel, LCD_INK, 0);
    lv_obj_set_width(titleLabel, lv_pct(100));
    lv_obj_set_style_text_align(titleLabel, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(titleLabel, LV_LABEL_LONG_MODE_CLIP);
    char titleBuf[CardStore::Card::TITLE_LEN];
    strncpy(titleBuf, card.title, sizeof(titleBuf) - 1);
    titleBuf[sizeof(titleBuf) - 1] = '\0';
    toUpperAscii(titleBuf, sizeof(titleBuf));
    const lv_font_t* titleFont = fitTitleText(titleBuf, sizeof(titleBuf), tileContentWidth());
    lv_obj_set_style_text_font(titleLabel, titleFont, 0);
    lv_label_set_text(titleLabel, titleBuf);

#ifdef CARDAPP_SIM_TEST_HOOKS
    // Nexus 474052c6 (Jared: "compare its rendered text width with the
    // tile's inner width and post the numbers") — printed, not asserted,
    // so a mockup run always finishes and dumps a full table rather than
    // aborting on the first offender.
    {
        lv_coord_t renderedW = measureTextWidth(titleBuf, titleFont);
        lv_coord_t avail = tileContentWidth();
        printf("[selfcheck] title=\"%-16s\" renderedWidth=%3d tileContentWidth=%3d %s\n",
               titleBuf, (int)renderedW, (int)avail, renderedW <= avail ? "OK" : "OVERFLOW");
    }
    {
        // Nexus 474052c6 round 2 (Jared: OPENAI tile's label sat on the
        // bottom edge — "add that check to the self-check"). gapCount is
        // the number of pad_row(1) gaps the flex column actually inserts:
        // icon+title for a bulb tile (1 gap), icon+valueRow+title otherwise
        // (2). Slack splits evenly top/bottom under FLEX_ALIGN_CENTER, so
        // the worst-case (content fills the tile, zero slack) bottom gap
        // is exactly TILE_BOTTOM_PAD — this prints the real number per tile
        // rather than trusting that in the abstract.
        lv_coord_t titleH = lv_font_get_line_height(titleFont);
        int gapCount = bulbTile ? 1 : 2;
        lv_coord_t contentH = selfCheckIconH + titleH + gapCount * 1;
        if (!bulbTile) contentH += selfCheckValueRowH;
        // Matches buildGrid()'s own pageCount math (Nexus 5d594c75) so this
        // reflects the row height a tile actually gets right now, not the
        // old always-reserve-the-pager-strip assumption.
        int selfCheckOrder[CardStore::MAX_CARDS];
        size_t selfCheckPageCount = (visibleIndices(selfCheckOrder) + TILES_PER_PAGE - 1) / TILES_PER_PAGE;
        lv_coord_t pagerH = selfCheckPageCount <= 1 ? 0 : PAGER_STRIP_H;
        lv_coord_t innerH = tileOuterHeight(pagerH) - TILE_PAD - TILE_BOTTOM_PAD;
        lv_coord_t slack = innerH - contentH;
        lv_coord_t bottomGap = TILE_BOTTOM_PAD + (slack > 0 ? slack / 2 : 0);
        printf("[selfcheck] title=\"%-16s\" contentH=%3d innerH=%3d bottomGap=%3d %s\n",
               titleBuf, (int)contentH, (int)innerH, (int)bottomGap,
               bottomGap >= 6 ? "OK" : "OVERFLOW");
    }
#endif

    // State dot, top-right corner — outside the flex flow so it floats
    // over the tile rather than taking a slot in the icon/value/title
    // stack (ticket AC: "state color as an accent bar not text color").
    //
    // Nexus 7175f3fc item 3: Ok and Neutral both mean "nothing to act on"
    // — Neutral is what nearly every plugin defaults to, so a dot that
    // shows the same muted color on almost every tile regardless of state
    // was the actual "they're all the same light-blue-ish dot" complaint,
    // not a wrong color mapping (colorForState() below was already
    // correct: green/amber/red for Ok/Warn/Err). Chose to hide the dot
    // for both Ok and Neutral rather than Ok alone — Warn (amber) and Err
    // (red) are the only two states actually worth a buyer's attention,
    // so those are now the only two that ever draw anything here.
    if (card.state == CardStore::CardState::Warn || card.state == CardStore::CardState::Err) {
        lv_obj_t* dot = lv_obj_create(t);
        lv_obj_add_flag(dot, LV_OBJ_FLAG_IGNORE_LAYOUT);
        lv_obj_clear_flag(dot, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(dot, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_size(dot, 10, 10);
        lv_obj_set_style_radius(dot, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_color(dot, colorForState(card.state), 0);
        lv_obj_set_style_bg_opa(dot, LV_OPA_COVER, 0);
        // A thin dark ring so the dot reads the same way on every tile
        // color — without it, a dot's hue visually shifts with the tile's
        // own accent color (simultaneous contrast, Nexus 365ba2c6 ticket
        // items 3+4).
        lv_obj_set_style_border_width(dot, 1, 0);
        lv_obj_set_style_border_color(dot, LCD_GROUND, 0);
        lv_obj_set_style_border_opa(dot, LV_OPA_70, 0);
        lv_obj_set_style_shadow_width(dot, 0, 0);
        lv_obj_align(dot, LV_ALIGN_TOP_RIGHT, -4, 4);
    }
}

// Nexus b72414ab items 1+2: "I can not easily get to the second page" —
// swipe alone wasn't discoverable or reliable on this resistive/
// capacitive panel. The whole strip is now one big tap target (>=40px
// tall, not just the old 6px dots): right half of the panel -> next
// page, left half -> previous — see pagerStripClickedHandler(). "<"/">"
// chevrons at the strip's edges are a visual hint that paging exists,
// shown together whenever there's more than one page; they don't gate
// the tap itself, which wraps the same way swipe and the encoder already
// do, so hiding "<" on page 1 doesn't make the left half stop working —
// it just stops hinting there's a *previous* page specifically.
void CardApp::buildDots(lv_obj_t* parent, size_t pageCount, size_t page) {
    lv_obj_t* strip = lv_obj_create(parent);
    lv_obj_set_style_pad_all(strip, 0, 0);
    lv_obj_set_style_bg_opa(strip, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(strip, 0, 0);
    lv_obj_set_style_radius(strip, 0, 0);
    lv_obj_set_style_shadow_width(strip, 0, 0);
    lv_obj_clear_flag(strip, LV_OBJ_FLAG_SCROLLABLE);

    // One page -> nothing to page to: no dots, no chevrons, no tap target,
    // and (Nexus 5d594c75 — Kevin's hardware photo: "about 20% of the
    // screen" sitting empty under a single-page 3x3) no reserved height
    // either. The old code called lv_obj_set_size(strip, ..., PAGER_STRIP_H)
    // unconditionally above this check, so `strip` always claimed 40 of
    // gridContainer's 240px even when it drew nothing — gridArea's
    // flex_grow(1) sibling only ever got what `strip` left over. Sizing
    // `strip` to 0 here instead lets gridArea's flex_grow claim the full
    // column height, so the three grid rows split 100% of it.
    if (pageCount <= 1) {
        lv_obj_set_size(strip, lv_pct(100), 0);
        lv_obj_clear_flag(strip, LV_OBJ_FLAG_CLICKABLE);
        return;
    }

    lv_obj_set_size(strip, lv_pct(100), PAGER_STRIP_H);
    lv_obj_add_flag(strip, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(strip, pagerStripClickedHandler, LV_EVENT_CLICKED, this);

    if (page > 0) {
        lv_obj_t* leftChevron = lv_label_create(strip);
        lv_obj_clear_flag(leftChevron, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_text_color(leftChevron, LCD_MUTED, 0);
        lv_label_set_text(leftChevron, LV_SYMBOL_LEFT);
        lv_obj_align(leftChevron, LV_ALIGN_LEFT_MID, 8, 0);
    }
    if (page + 1 < pageCount) {
        lv_obj_t* rightChevron = lv_label_create(strip);
        lv_obj_clear_flag(rightChevron, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_text_color(rightChevron, LCD_MUTED, 0);
        lv_label_set_text(rightChevron, LV_SYMBOL_RIGHT);
        lv_obj_align(rightChevron, LV_ALIGN_RIGHT_MID, -8, 0);
    }

    // The dots themselves, centered in the strip — on top of (same parent
    // as) the clickable strip, but with CLICKABLE cleared on the row and
    // every dot, so a tap landing visually on a dot still resolves to
    // `strip` underneath (the same "clickable button, non-clickable label
    // inside it" pattern buildTile() already relies on).
    lv_obj_t* row = lv_obj_create(strip);
    lv_obj_align(row, LV_ALIGN_CENTER, 0, 0);
    lv_obj_set_size(row, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_all(row, 0, 0);
    lv_obj_set_style_pad_column(row, 5, 0);
    lv_obj_set_style_bg_opa(row, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(row, 0, 0);
    lv_obj_set_style_radius(row, 0, 0);
    lv_obj_set_style_shadow_width(row, 0, 0);
    lv_obj_clear_flag(row, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(row, LV_OBJ_FLAG_CLICKABLE);

    for (size_t i = 0; i < pageCount; i++) {
        lv_obj_t* dot = lv_obj_create(row);
        lv_obj_clear_flag(dot, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(dot, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_size(dot, 6, 6);
        lv_obj_set_style_radius(dot, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_color(dot, i == page ? LCD_ACCENT : LCD_MUTED, 0);
        lv_obj_set_style_bg_opa(dot, i == page ? LV_OPA_COVER : LV_OPA_50, 0);
        lv_obj_set_style_border_width(dot, 0, 0);
        lv_obj_set_style_shadow_width(dot, 0, 0);
    }
}

// Called every onTick() while in Grid mode and no full rebuild is needed
// (CardStore::version() unchanged) — the clock and connection indicator
// both change on their own schedule, independent of the tile data.
void CardApp::refreshHeaderStyles() {
    if (timeLabel) {
        char buf[12];
        ConsoleClock::formatTime(buf, sizeof(buf));
        lv_label_set_text(timeLabel, buf);
    }
    if (connDot && connWordLabel) {
        ConnectionStatus::State s = ConnectionStatus::current();
        lv_color_t color = s == ConnectionStatus::State::Connected ? LCD_OK
                          : (s == ConnectionStatus::State::Waiting ||
                             s == ConnectionStatus::State::Reconnecting) ? LCD_WARN
                          : LCD_MUTED; // Not paired: grey, not red — this is a fresh device's normal
                                       // starting state, not a fault (Nexus 7175f3fc item 5 "say which you chose").
        lv_obj_set_style_bg_color(connDot, color, 0);
        lv_obj_set_style_bg_opa(connDot, LV_OPA_COVER, 0);
        lv_label_set_text(connWordLabel, ConnectionStatus::stateWord(s));
        lv_obj_set_style_text_color(connWordLabel, color, 0);
    }
    if (updateBadgeLabel) {
        String available;
        if (OtaWorker::availableVersion(available)) {
            char buf[24];
            snprintf(buf, sizeof(buf), "Update v%s", available.c_str());
            lv_label_set_text(updateBadgeLabel, buf);
        } else {
            lv_label_set_text(updateBadgeLabel, "");
        }
    }
}

// Tap-to-expand detail for the connection indicator (Nexus 7175f3fc item
// 5: "Tap it to show the host name or IP, the time of the last push, and
// the token age."). A full-screen dim overlay over `root`, same shape as
// Pairing's showNewCodeConfirm() — dismissed by a tap anywhere on it.
void CardApp::showConnDetail() {
    if (!root || connDetailOverlay) return;

    connDetailOverlay = lv_obj_create(root);
    lv_obj_set_size(connDetailOverlay, lv_pct(100), lv_pct(100));
    lv_obj_set_style_bg_color(connDetailOverlay, LCD_GROUND, 0);
    lv_obj_set_style_bg_opa(connDetailOverlay, LV_OPA_80, 0);
    lv_obj_set_style_border_width(connDetailOverlay, 0, 0);
    lv_obj_set_style_radius(connDetailOverlay, 0, 0);
    lv_obj_add_flag(connDetailOverlay, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(connDetailOverlay, connDetailDismissHandler, LV_EVENT_CLICKED, this);

    lv_obj_t* box = lv_obj_create(connDetailOverlay);
    lv_obj_set_size(box, lv_pct(85), LV_SIZE_CONTENT);
    lv_obj_center(box);
    lv_obj_set_flex_flow(box, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_all(box, 10, 0);
    lv_obj_set_style_bg_color(box, LCD_CELL, 0);
    lv_obj_set_style_bg_opa(box, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(box, 0, 0);
    lv_obj_set_style_radius(box, 10, 0);
    lv_obj_set_style_shadow_width(box, 0, 0);
    // Deliberately not CLICKABLE: a tap landing on the box still falls
    // through to connDetailOverlay's own handler underneath it, so "tap
    // anywhere" really means anywhere, box included.

    lv_obj_t* msg = lv_label_create(box);
    lv_obj_set_style_text_color(msg, LCD_INK, 0);
    lv_label_set_long_mode(msg, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_width(msg, lv_pct(100));
    lv_label_set_text(msg, ConnectionStatus::detailText().c_str());

    // Nexus ad98fbf6 (Gap #4) / Jared: the same Check-for-update/Update-now
    // control Settings has, also here in the header detail - clickable, so
    // (unlike `box` and the two labels above it) a tap landing on it must
    // NOT fall through to connDetailOverlay's dismiss handler underneath.
    buildUpdateRow(box);

    lv_obj_t* hint = lv_label_create(box);
    lv_obj_set_style_text_color(hint, LCD_MUTED, 0);
    lv_obj_set_style_pad_top(hint, 8, 0);
    lv_label_set_text(hint, "Tap anywhere to close");
}

void CardApp::hideConnDetail() {
    if (connDetailOverlay) {
        lv_obj_del(connDetailOverlay);
        connDetailOverlay = nullptr;
        updateRowLabel = nullptr;
        updateRowBtn = nullptr;
        updateRowBtnLabel = nullptr;
    }
}

void CardApp::refreshGridStyles() {
    uint32_t now = millis();
    for (size_t i = 0; i < TILES_PER_PAGE; i++) {
        Tile& tile = tiles[i];
        if (tile.cardIndex < 0 || !tile.container) continue; // placeholder slot

        // Find the current card for this tile by id — CardStore slots can
        // shift on reboot-reload, so look up by stable id, not index. Moved
        // ahead of the feedback-restore block below (Nexus ed8273ef) so that
        // block can pick the right lit/outline bulb variant for the card's
        // CURRENT state, not whatever it was when the tile was last built.
        const CardStore::Card* card = nullptr;
        for (size_t j = 0; j < CardStore::count(); j++) {
            const CardStore::Card* c = CardStore::at(j);
            if (c && strcmp(c->id, tile.id) == 0) { card = c; break; }
        }
        if (!card) continue;

        // Safety net only — see Tile::pendingSinceMs's doc comment.
        if (tile.pending && now - tile.pendingSinceMs > PENDING_TIMEOUT_MS) {
            tile.pending = false;
            lv_obj_set_style_border_color(tile.container, LCD_ERR, 0);
            tile.feedbackUntilMs = now + FEEDBACK_MS;
        }

        if (tile.feedbackUntilMs != 0) {
            if (now < tile.feedbackUntilMs) continue; // still showing pressed/success/fail — leave it alone
            tile.feedbackUntilMs = 0;
            lv_obj_set_style_border_width(tile.container, 0, 0);
            if (tile.iconObj) {
                lv_obj_clean(tile.iconObj);
                if (TwemojiIcons::has(tile.icon)) {
                    TwemojiIcons::drawInto(tile.iconObj, tile.icon, card->state == CardStore::CardState::Ok, iconBoxSizeFor(tile.icon));
                } else {
                    lv_color_t tileBg = lv_obj_get_style_bg_color(tile.container, LV_PART_MAIN);
                    CardIcons::drawInto(tile.iconObj, tile.icon, LCD_INK, tileBg, 30);
                }
            }
        }

        // Aged cards render visibly greyed out — never silently shown as
        // current (ticket AC). Fading the whole tile's opacity (not just
        // its background) dims the icon and text together in one step.
        bool expired = CardStore::isExpired(*card, now);
        lv_obj_set_style_opa(tile.container, expired ? LV_OPA_50 : LV_OPA_COVER, 0);
    }
}

void CardApp::goToPage(int page) {
    int pageOrder[CardStore::MAX_CARDS];
    size_t n = visibleIndices(pageOrder);
    size_t pageCount = n == 0 ? 1 : (n + TILES_PER_PAGE - 1) / TILES_PER_PAGE;
    if (page < 0) page = (int)pageCount - 1;
    if (page >= (int)pageCount) page = 0;
    noteActivity();
    if (page == currentPage) return;
    currentPage = page;
    if (!root) return;
    lv_obj_clean(root);
    buildGrid();
}

void CardApp::noteActivity() {
    lastActivityMs = millis();
}

bool CardApp::isPaired() const {
    return ConnectionStatus::current() != ConnectionStatus::State::NotPaired;
}

void CardApp::onTileTapped(Tile& tile) {
    noteActivity();

    int8_t slot = (int8_t)(&tile - tiles);
    lv_indev_t* indev = lv_indev_active();
    lv_point_t releasePoint{-1, -1};
    if (indev) lv_indev_get_point(indev, &releasePoint);

    // Nexus b72414ab item 3: the press that led to this CLICKED turned
    // into a page swipe along the way (gridGestureHandler already fired,
    // strictly before this, since a gesture only ever resolves while the
    // finger is still down) — don't also run the tile's tap action.
    if (gestureSuppressesTap) {
        gestureSuppressesTap = false;
        TouchLog::recordOutcome(releasePoint.x, releasePoint.y, slot, tile.id, TouchLog::Outcome::GestureSwipe);
        return;
    }

    // Nexus 83151cc1: edge/dwell/debounce gate — see classifyTouchForGate()
    // above. Catches a tap LVGL itself is happy to call CLICKED (released
    // over the same object it was pressed on) but that this badge still
    // shouldn't act on: started in the edge dead zone, held for less than
    // MIN_PRESS_HOLD_MS, or came in faster than TAP_DEBOUNCE_MS after the
    // last one that fired.
    TouchLog::Outcome gate = classifyTouchForGate(pressStartPoint, pressStartMs, lastAcceptedTapMs, millis());
    if (gate != TouchLog::Outcome::Accepted) {
        TouchLog::recordOutcome(releasePoint.x, releasePoint.y, slot, tile.id, gate);
        return;
    }
    lastAcceptedTapMs = millis();
    TouchLog::recordOutcome(releasePoint.x, releasePoint.y, slot, tile.id, TouchLog::Outcome::Accepted);

    if (tile.cardIndex < 0) return; // placeholder, not a real card
    const CardStore::Card* card = CardStore::at(tile.cardIndex);
    if (!card) return;
    if (card->type == CardStore::CardType::Button) {
        runButtonAction(tile, *card);
    } else {
        showDetailFor(tile.cardIndex);
    }
}

// Stream-Deck-style: a button tile's tap runs its action right there —
// pressed, then success or fail — instead of drilling into Detail first
// (ticket: "HA button tiles that go pressed, then success or fail").
//
// Nexus de310768: this used to block the whole UI task on the actual
// network call (up to ~12s chained worst case — HA-direct's handleTap()
// does a service call THEN a re-fetch, each with its own multi-second
// timeout, against a host that might never answer) — Kevin's "lag... a
// few seconds before I can click the button again" was this freeze, not a
// debounce. ActionWorker::submit() hands the tap to its own task and
// returns immediately; the tile shows "pressed" right away and stays that
// way until applyActionResult() paints ok/fail once the result shows up,
// same visual language as before, just not on this call stack.
void CardApp::runButtonAction(Tile& tile, const CardStore::Card& card) {
    if (!tile.container) return;
    lv_obj_set_style_border_width(tile.container, 3, 0);
    lv_obj_set_style_border_color(tile.container, LCD_INK, 0);
    tile.feedbackUntilMs = 0; // any earlier ok/fail border is stale now — a new attempt is in flight
    tile.pending = true;
    tile.pendingSinceMs = millis();
    if (!ActionWorker::submit(card.id)) {
        // Queue full (worker is several taps behind) — tell the user now
        // rather than silently drop the tap.
        tile.pending = false;
        lv_obj_set_style_border_color(tile.container, LCD_ERR, 0);
        tile.feedbackUntilMs = millis() + FEEDBACK_MS;
    }
}

// Nexus de310768: matches a finished ActionWorker result back to whichever
// UI it belongs to, by card id (not by index — a grid rebuild or Detail
// navigation can happen while a result is still in flight). Gated on the
// CURRENT mode, not "whichever mode was active when the tap was sent": if
// the user has since left Grid, lv_obj_clean(root) already tore down every
// Tile::container this function would otherwise touch (same for Detail's
// detailActionStatus) — those pointers are dangling by then, not just
// stale, so touching them outside their own mode would be a use-after-free,
// not just a wrong paint. A result for a screen nobody's looking at any
// more is simply dropped; it was already logged by ActionWorker (serial +
// GET /action-status) regardless of what the UI does with it here.
void CardApp::applyActionResult(const ActionWorker::Result& result) {
    // Nexus 83151cc1: attach what this tap actually called to its
    // /touch-log entry, independent of mode — a result for a screen
    // nobody's looking at any more still deserves to show up there.
    TouchLog::noteActionTarget(result.cardId, result.target);

    if (mode == Mode::Grid) {
        for (Tile& t : tiles) {
            if (!t.pending || t.cardIndex < 0 || !t.container) continue;
            if (strcmp(t.id, result.cardId) != 0) continue;
            t.pending = false;
            lv_obj_set_style_border_color(t.container, result.ok ? LCD_OK : LCD_ERR, 0);
            if (t.iconObj) {
                lv_obj_clean(t.iconObj);
                lv_obj_t* fb = lv_label_create(t.iconObj);
                lv_obj_set_style_text_font(fb, &lv_font_montserrat_28, 0);
                lv_obj_set_style_text_color(fb, LCD_INK, 0);
                lv_label_set_text(fb, result.ok ? LV_SYMBOL_OK : LV_SYMBOL_CLOSE);
                lv_obj_center(fb);
            }
            t.feedbackUntilMs = millis() + FEEDBACK_MS;
        }
    } else if (mode == Mode::Detail) {
        if (detailActionPendingCardId[0] && detailActionStatus &&
            strcmp(detailActionPendingCardId, result.cardId) == 0) {
            detailActionPendingCardId[0] = '\0';
            lv_label_set_text(detailActionStatus, result.ok ? "sent" : "failed to reach host");
            lv_obj_set_style_text_color(detailActionStatus, result.ok ? LCD_OK : LCD_ERR, 0);
        }
    }
}

// ---------------------------------------------------------------------
// Detail
// ---------------------------------------------------------------------

void CardApp::showDetailFor(int cardIndex) {
    if (!root) return;
    const CardStore::Card* card = CardStore::at(cardIndex);
    if (!card) return;

    mode = Mode::Detail;
    detailIndex = cardIndex;
    strncpy(detailCardId, card->id, CardStore::Card::ID_LEN - 1);
    detailCardId[CardStore::Card::ID_LEN - 1] = '\0';
    lv_obj_clean(root);
    gridContainer = nullptr;
    // Nexus de310768: a pending tap belongs to whichever card was showing
    // when it was sent, not whatever card Detail happens to be showing when
    // the result arrives — clear it on entry so stepDetail()'s encoder/
    // swipe cycling never carries a stale "waiting..." into a card that
    // never had a tap in flight.
    detailActionPendingCardId[0] = '\0';
    buildDetail(*card);
}

void CardApp::buildDetail(const CardStore::Card& card) {
    detailContainer = lv_obj_create(root);
    lv_obj_set_size(detailContainer, lv_pct(100), lv_pct(100));
    lv_obj_set_flex_flow(detailContainer, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_all(detailContainer, 0, 0);
    lv_obj_set_style_bg_color(detailContainer, LCD_GROUND, 0);
    lv_obj_set_style_bg_opa(detailContainer, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(detailContainer, 0, 0);
    lv_obj_set_style_radius(detailContainer, 0, 0);
    lv_obj_set_style_shadow_width(detailContainer, 0, 0);
    lv_obj_clear_flag(detailContainer, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(detailContainer, detailGestureHandler, LV_EVENT_GESTURE, this);

    // Header bar: the card's own accent color, a left-aligned back arrow
    // and icon+title sharing it — one big, stable, always-the-same-spot
    // tap target for Back (ticket AC: capacitive-touch-friendly), not the
    // old floating bottom-mid button.
    detailHeaderBar = lv_obj_create(detailContainer);
    lv_obj_set_size(detailHeaderBar, lv_pct(100), 40);
    lv_obj_set_flex_flow(detailHeaderBar, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(detailHeaderBar, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_all(detailHeaderBar, 6, 0);
    lv_obj_set_style_pad_column(detailHeaderBar, 6, 0);
    lv_obj_set_style_bg_color(detailHeaderBar, cardColor(card, LCD_CELL), 0);
    lv_obj_set_style_bg_opa(detailHeaderBar, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(detailHeaderBar, 0, 0);
    lv_obj_set_style_radius(detailHeaderBar, 0, 0);
    lv_obj_set_style_shadow_width(detailHeaderBar, 0, 0);
    lv_obj_clear_flag(detailHeaderBar, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(detailHeaderBar, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(detailHeaderBar, backClickedHandler, LV_EVENT_CLICKED, this);

    lv_obj_t* backArrow = lv_label_create(detailHeaderBar);
    lv_obj_set_style_text_color(backArrow, LCD_INK, 0);
    lv_obj_set_style_text_font(backArrow, &lv_font_montserrat_22, 0);
    lv_label_set_text(backArrow, LV_SYMBOL_LEFT);

    if (card.icon != CardStore::CardIcon::None) {
        if (TwemojiIcons::has(card.icon)) {
            TwemojiIcons::create(detailHeaderBar, card.icon, card.state == CardStore::CardState::Ok, 24);
        } else {
            CardIcons::create(detailHeaderBar, card.icon, LCD_INK, cardColor(card, LCD_CELL), 24);
        }
    }

    detailTitle = lv_label_create(detailHeaderBar);
    lv_obj_set_style_text_color(detailTitle, LCD_INK, 0);
    lv_obj_set_style_text_font(detailTitle, &lv_font_montserrat_22, 0);
    char detailTitleBuf[CardStore::Card::TITLE_LEN];
    strncpy(detailTitleBuf, card.title, sizeof(detailTitleBuf) - 1);
    detailTitleBuf[sizeof(detailTitleBuf) - 1] = '\0';
    toUpperAscii(detailTitleBuf, sizeof(detailTitleBuf));
    lv_label_set_text(detailTitle, detailTitleBuf);

    lv_obj_t* body = lv_obj_create(detailContainer);
    lv_obj_set_width(body, lv_pct(100));
    lv_obj_set_flex_grow(body, 1);
    lv_obj_set_flex_flow(body, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(body, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_all(body, 8, 0);
    lv_obj_set_style_bg_opa(body, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(body, 0, 0);
    lv_obj_set_style_radius(body, 0, 0);
    lv_obj_set_style_shadow_width(body, 0, 0);
    lv_obj_clear_flag(body, LV_OBJ_FLAG_SCROLLABLE);

    detailValue = lv_label_create(body);
    lv_obj_set_style_text_color(detailValue, LCD_INK, 0);
    char buf[24];
    if (card.unit[0] && unitIsPrefix(card.unit)) {
        snprintf(buf, sizeof(buf), "%s%s", card.unit, card.value);
    } else {
        // Nexus 7570e7e5: a word unit ("tok") gets a space; "F", "%" stay tight.
        const bool wordUnit = card.unit[0] && card.unit[1] && isalpha((unsigned char)card.unit[0]);
        snprintf(buf, sizeof(buf), "%s%s%s", card.value, wordUnit ? " " : "", card.unit[0] ? card.unit : "");
    }
    // Nexus 7570e7e5: always the FULL text. 48 px as before when it fits,
    // otherwise the largest of 28 / 22 / 14 that fits the body's 304 px
    // (320 minus the 8 px pad each side), so "9,999,999,999 tok" is never
    // cut off at either edge.
    lv_obj_set_style_text_font(detailValue, fitDetailFont(buf), 0);
    lv_label_set_text(detailValue, buf);

    detailSubtitle = lv_label_create(body);
    lv_obj_set_style_text_color(detailSubtitle, LCD_MUTED, 0);
    lv_obj_set_style_pad_top(detailSubtitle, 4, 0);
    lv_label_set_text(detailSubtitle, card.subtitle);

    if (card.trendCount >= 2) {
        detailChart = lv_chart_create(body);
        lv_obj_set_size(detailChart, lv_pct(92), 70);
        lv_obj_set_style_pad_top(detailChart, 10, 0);
        lv_chart_set_type(detailChart, LV_CHART_TYPE_LINE);
        lv_chart_set_point_count(detailChart, card.trendCount);
        lv_obj_set_style_bg_opa(detailChart, LV_OPA_TRANSP, 0);
        lv_obj_set_style_border_width(detailChart, 0, 0);
        lv_chart_set_div_line_count(detailChart, 0, 0);
        detailChartSeries = lv_chart_add_series(detailChart, cardColor(card, LCD_ACCENT), LV_CHART_AXIS_PRIMARY_Y);
        for (uint8_t i = 0; i < card.trendCount; i++) {
            lv_chart_set_next_value(detailChart, detailChartSeries, (int32_t)card.trend[i]);
        }
    } else {
        detailChart = nullptr;
        detailChartSeries = nullptr;
    }

    // Only reachable by encoder-cycling Detail onto a button card — a
    // direct tap on a button tile never leaves the grid (onTileTapped()).
    if (card.type == CardStore::CardType::Button) {
        detailActionBtn = lv_btn_create(body);
        lv_obj_set_size(detailActionBtn, lv_pct(90), 48);
        lv_obj_set_style_bg_color(detailActionBtn, cardColor(card, LCD_ACCENT), 0);
        lv_obj_add_event_cb(detailActionBtn, actionClickedHandler, LV_EVENT_CLICKED, this);
        lv_obj_t* actionLabel = lv_label_create(detailActionBtn);
        lv_obj_center(actionLabel);
        lv_label_set_text(actionLabel, "Tap to run");

        detailActionStatus = lv_label_create(body);
        lv_obj_set_style_text_color(detailActionStatus, LCD_MUTED, 0);
        lv_label_set_text(detailActionStatus, ActionClient::hasHost() ? "" : "no host paired yet");
    } else {
        detailActionBtn = nullptr;
        detailActionStatus = nullptr;
    }

    // Footer, pinned to the bottom by body's flex_grow above rather than
    // an absolute offset: "Updated Xm ago" (left) / "n/N" (right).
    lv_obj_t* footer = lv_obj_create(detailContainer);
    lv_obj_set_size(footer, lv_pct(100), 22);
    lv_obj_set_flex_flow(footer, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(footer, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_all(footer, 0, 0);
    lv_obj_set_style_pad_left(footer, 8, 0);
    lv_obj_set_style_pad_right(footer, 8, 0);
    lv_obj_set_style_bg_opa(footer, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(footer, 0, 0);
    lv_obj_set_style_radius(footer, 0, 0);
    lv_obj_set_style_shadow_width(footer, 0, 0);
    lv_obj_clear_flag(footer, LV_OBJ_FLAG_SCROLLABLE);

    detailAge = lv_label_create(footer);
    lv_obj_set_style_text_color(detailAge, LCD_MUTED, 0);
    lv_label_set_text(detailAge, "");

    detailPos = lv_label_create(footer);
    lv_obj_set_style_text_color(detailPos, LCD_MUTED, 0);
    lv_label_set_text(detailPos, "");

    refreshDetailStyles();
}

void CardApp::refreshDetailStyles() {
    if (!detailAge || detailIndex < 0) return;
    const CardStore::Card* card = CardStore::at(detailIndex);
    if (!card) return;

    uint32_t now = millis();

    // Safety net only — ActionWorker's own timeouts mean a result always
    // shows up within a few seconds; this just stops "sending..." sticking
    // forever in the one case a result ever got lost (Nexus de310768).
    if (detailActionPendingCardId[0] && detailActionStatus &&
        now - detailActionPendingSinceMs > PENDING_TIMEOUT_MS) {
        detailActionPendingCardId[0] = '\0';
        lv_label_set_text(detailActionStatus, "no response");
        lv_obj_set_style_text_color(detailActionStatus, LCD_ERR, 0);
    }
    bool expired = CardStore::isExpired(*card, now);
    char buf[32];
    formatAge(buf, sizeof(buf), CardStore::ageMinutes(*card, now), expired);
    lv_label_set_text(detailAge, buf);
    lv_obj_set_style_text_color(detailAge, expired ? LCD_ERR : LCD_MUTED, 0);
    if (detailValue) lv_obj_set_style_text_color(detailValue, expired ? LCD_MUTED : LCD_INK, 0);

    if (detailPos) {
        int order[CardStore::MAX_CARDS];
        size_t n = visibleIndices(order);
        size_t pos = 1;
        for (size_t i = 0; i < n; i++) {
            if (order[i] == detailIndex) { pos = i + 1; break; }
        }
        char posBuf[16];
        snprintf(posBuf, sizeof(posBuf), "%u/%u", (unsigned)pos, (unsigned)n);
        lv_label_set_text(detailPos, posBuf);
    }
}

void CardApp::stepDetail(int direction) {
    int order[CardStore::MAX_CARDS];
    size_t n = visibleIndices(order);
    if (n == 0) return;

    size_t pos = 0;
    for (size_t i = 0; i < n; i++) {
        if (order[i] == detailIndex) { pos = i; break; }
    }
    int next = (int)pos + direction;
    if (next < 0) next = (int)n - 1;
    if (next >= (int)n) next = 0;

    showDetailFor(order[next]);
}

// ---------------------------------------------------------------------
// Pairing (Nexus 2f45b023, ported unchanged in spirit onto the new root)
// ---------------------------------------------------------------------

void CardApp::showPairing() {
    if (!root) return;
    mode = Mode::Pairing;
    lv_obj_clean(root);
    gridContainer = nullptr;
    detailContainer = nullptr;
    settingsContainer = nullptr;
    confirmOverlay = nullptr;
    pairSuccessShown = false;
    AuthToken::generatePairCode(); // always a fresh code when the Pair screen is opened
    buildPairing();
}

void CardApp::buildPairing() {
    pairingContainer = lv_obj_create(root);
    lv_obj_set_size(pairingContainer, lv_pct(100), lv_pct(100));
    lv_obj_set_flex_flow(pairingContainer, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_all(pairingContainer, 8, 0);
    lv_obj_set_style_bg_color(pairingContainer, LCD_GROUND, 0);
    lv_obj_set_style_bg_opa(pairingContainer, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(pairingContainer, 0, 0);
    lv_obj_set_style_radius(pairingContainer, 0, 0);
    lv_obj_set_style_shadow_width(pairingContainer, 0, 0);
    // Leaves clear room at the bottom for the fixed button row added to
    // `root` below, regardless of how long pairStatusLabel wraps (Nexus
    // 2f45b023 round 2).
    lv_obj_set_style_pad_bottom(pairingContainer, 58, 0);

    lv_obj_t* title = lv_label_create(pairingContainer);
    lv_obj_set_style_text_color(title, LCD_INK, 0);
    lv_label_set_text(title, "Pair a computer");

    // Deliberately no underline/link styling (Nexus 2f45b023) — the old
    // reveal looked like a hyperlink, the wrong affordance for a secret.
    pairCodeLabel = lv_label_create(pairingContainer);
    lv_obj_set_style_text_font(pairCodeLabel, &lv_font_montserrat_28, 0);
    lv_obj_set_style_text_color(pairCodeLabel, LCD_INK, 0);
    lv_obj_set_style_pad_top(pairCodeLabel, 8, 0);
    lv_label_set_text(pairCodeLabel, "");

    pairStatusLabel = lv_label_create(pairingContainer);
    lv_obj_set_style_text_color(pairStatusLabel, LCD_MUTED, 0);
    lv_label_set_long_mode(pairStatusLabel, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_width(pairStatusLabel, lv_pct(100));
    lv_obj_set_style_pad_top(pairStatusLabel, 8, 0);
    lv_label_set_text(pairStatusLabel, "");

    lv_obj_t* buttonRow = lv_obj_create(root);
    lv_obj_set_size(buttonRow, lv_pct(100), 44);
    lv_obj_align(buttonRow, LV_ALIGN_BOTTOM_MID, 0, -6);
    lv_obj_set_flex_flow(buttonRow, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_all(buttonRow, 0, 0);
    lv_obj_set_style_pad_left(buttonRow, 8, 0);
    lv_obj_set_style_pad_right(buttonRow, 8, 0);
    lv_obj_set_style_pad_column(buttonRow, 8, 0);
    lv_obj_set_style_bg_opa(buttonRow, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(buttonRow, 0, 0);
    lv_obj_set_style_radius(buttonRow, 0, 0);
    lv_obj_set_style_shadow_width(buttonRow, 0, 0);

    lv_obj_t* backBtn = lv_btn_create(buttonRow);
    lv_obj_set_flex_grow(backBtn, 1);
    lv_obj_set_height(backBtn, lv_pct(100));
    lv_obj_add_event_cb(backBtn, pairingBackClickedHandler, LV_EVENT_CLICKED, this);
    lv_obj_t* backLabel = lv_label_create(backBtn);
    lv_obj_center(backLabel);
    lv_label_set_text(backLabel, "Back");

    lv_obj_t* newCodeBtn = lv_btn_create(buttonRow);
    lv_obj_set_flex_grow(newCodeBtn, 1);
    lv_obj_set_height(newCodeBtn, lv_pct(100));
    lv_obj_add_event_cb(newCodeBtn, newCodeClickedHandler, LV_EVENT_CLICKED, this);
    lv_obj_t* newCodeLabel = lv_label_create(newCodeBtn);
    lv_label_set_long_mode(newCodeLabel, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_width(newCodeLabel, lv_pct(100));
    lv_obj_set_style_text_align(newCodeLabel, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_center(newCodeLabel);
    lv_label_set_text(newCodeLabel, "New pairing code");

    refreshPairingStyles();
}

void CardApp::refreshPairingStyles() {
    if (!pairCodeLabel || !pairStatusLabel) return;

    // Nexus 365ba2c6: a successful pair used to fall straight into the same
    // "this code is no longer active" wording a plain unused timeout shows
    // — Kevin read that as an error ("wtf, did it fail?"). AuthToken can
    // now tell "consumed by a real pair" apart from "expired, never used";
    // this branch owns the success screen and its own PAIR_SUCCESS_MS
    // auto-return, checked from onTick().
    if (AuthToken::pairCodeConsumed()) {
        if (!pairSuccessShown) {
            pairSuccessShown = true;
            pairSuccessAtMs = millis();
        }
        lv_label_set_text(pairCodeLabel, LV_SYMBOL_OK);
        lv_label_set_text(pairStatusLabel, "Paired with this computer.");
        return;
    }
    pairSuccessShown = false;

    char codeBuf[8];
    formatPairCode(codeBuf, sizeof(codeBuf), AuthToken::currentPairCode());
    lv_label_set_text(pairCodeLabel, codeBuf);

    char statusBuf[160];
    if (AuthToken::isLockedOut()) {
        char mmss[8];
        formatMMSS(mmss, sizeof(mmss), AuthToken::lockoutMsRemaining());
        snprintf(statusBuf, sizeof(statusBuf),
            "Too many wrong codes were entered. Pairing is locked for %s.", mmss);
    } else if (AuthToken::pairCodeActive()) {
        char mmss[8];
        formatMMSS(mmss, sizeof(mmss), AuthToken::pairCodeMsRemaining());
        snprintf(statusBuf, sizeof(statusBuf),
            "Open badge-console-host on your computer and enter this code "
            "under Pair. Valid for %s.", mmss);
    } else {
        // Only reached when the code actually expired unused — a
        // just-paired code is caught by the consumed branch above (ticket:
        // "Show 'code expired' only when it actually expired unused").
        snprintf(statusBuf, sizeof(statusBuf),
            "Code expired. Tap New pairing code below.");
    }
    lv_label_set_text(pairStatusLabel, statusBuf);
}

void CardApp::showNewCodeConfirm() {
    if (!root || confirmOverlay) return;

    confirmOverlay = lv_obj_create(root);
    lv_obj_set_size(confirmOverlay, lv_pct(100), lv_pct(100));
    lv_obj_set_style_bg_color(confirmOverlay, LCD_GROUND, 0);
    lv_obj_set_style_bg_opa(confirmOverlay, LV_OPA_80, 0);
    lv_obj_set_style_border_width(confirmOverlay, 0, 0);
    lv_obj_set_style_radius(confirmOverlay, 0, 0);

    lv_obj_t* box = lv_obj_create(confirmOverlay);
    lv_obj_set_size(box, lv_pct(85), LV_SIZE_CONTENT);
    lv_obj_center(box);
    lv_obj_set_flex_flow(box, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_all(box, 8, 0);
    lv_obj_set_style_bg_color(box, LCD_CELL, 0);
    lv_obj_set_style_bg_opa(box, LV_OPA_COVER, 0);

    lv_obj_t* msg = lv_label_create(box);
    lv_obj_set_style_text_color(msg, LCD_INK, 0);
    lv_label_set_long_mode(msg, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_width(msg, lv_pct(100));
    lv_label_set_text(msg, "Generate a new pairing code? The current code will stop working.");

    lv_obj_t* row = lv_obj_create(box);
    lv_obj_set_size(row, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_top(row, 8, 0);
    lv_obj_set_style_pad_column(row, 8, 0);
    lv_obj_set_style_bg_opa(row, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(row, 0, 0);

    lv_obj_t* cancelBtn = lv_btn_create(row);
    lv_obj_set_flex_grow(cancelBtn, 1);
    lv_obj_add_event_cb(cancelBtn, confirmNewCodeNoHandler, LV_EVENT_CLICKED, this);
    lv_obj_t* cancelLabel = lv_label_create(cancelBtn);
    lv_obj_center(cancelLabel);
    lv_label_set_text(cancelLabel, "Cancel");

    lv_obj_t* genBtn = lv_btn_create(row);
    lv_obj_set_flex_grow(genBtn, 1);
    lv_obj_set_style_bg_color(genBtn, LCD_ACCENT, 0);
    lv_obj_add_event_cb(genBtn, confirmNewCodeYesHandler, LV_EVENT_CLICKED, this);
    lv_obj_t* genLabel = lv_label_create(genBtn);
    lv_obj_center(genLabel);
    lv_label_set_text(genLabel, "Generate");
}

void CardApp::hideNewCodeConfirm() {
    if (confirmOverlay) {
        lv_obj_del(confirmOverlay);
        confirmOverlay = nullptr;
    }
}

// ---------------------------------------------------------------------
// Settings (Nexus b72414ab — the gear used to only ever open Pairing;
// "when I click on the setting icon.. it just goes to the pairing page,
// thought it would be something else.." — Kevin). A plain scrolling list
// of sections, header bar matching Detail's back-arrow chrome. Rows for
// Device info, Connection (+ Re-pair), Wi-Fi SSID, and now Check-for-
// update/Update-now (Nexus ad98fbf6) show real, live data off the same
// getters the rest of CardApp already reads; rows behind a ticket that
// hasn't landed yet (brightness — Display has no backlight-PWM HAL to
// drive either, Wi-Fi re-setup, sleep timeout, factory reset) render as
// inert "coming soon" rows rather than fake functionality that doesn't
// actually do anything.
// ---------------------------------------------------------------------

void CardApp::showSettings() {
    if (!root) return;
    mode = Mode::Settings;
    lv_obj_clean(root);
    gridContainer = nullptr;
    detailContainer = nullptr;
    pairingContainer = nullptr;
    pairCodeLabel = nullptr;
    pairStatusLabel = nullptr;
    confirmOverlay = nullptr;
    sleepContainer = nullptr;
    noteActivity();
    buildSettings();
}

void CardApp::showSleepSettings() {
    if (!root) return;
    mode = Mode::Sleep;
    lv_obj_clean(root);
    settingsContainer = nullptr;
    noteActivity();
    buildSleepSettings();
}

// Section header + card used by the Sleep & Display screen, which (unlike
// the tabbed Settings rows below) isn't squeezed into ~150px, so it keeps
// the heading-plus-card layout the pre-tabs Settings list used to use.
lv_obj_t* CardApp::buildSettingsSection(lv_obj_t* parent, const char* title) {
    lv_obj_t* section = lv_obj_create(parent);
    lv_obj_set_width(section, lv_pct(100));
    lv_obj_set_height(section, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(section, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_all(section, 8, 0);
    lv_obj_set_style_pad_row(section, 4, 0);
    lv_obj_set_style_bg_color(section, LCD_CELL, 0);
    lv_obj_set_style_bg_opa(section, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(section, 0, 0);
    lv_obj_set_style_radius(section, 8, 0);
    lv_obj_set_style_shadow_width(section, 0, 0);
    lv_obj_clear_flag(section, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(section, LV_OBJ_FLAG_CLICKABLE);

    lv_obj_t* heading = lv_label_create(section);
    lv_obj_set_style_text_color(heading, LCD_ACCENT, 0);
    lv_obj_set_style_text_font(heading, &lv_font_montserrat_12, 0);
    lv_label_set_text(heading, title);
    return section;
}

// Nexus 02dd5670: label left / value right on ONE line — replaces the old
// buildSettingsRow() (stacked label-above-value rows inside an LCD_CELL
// card per section) the pre-tabs scrolling Settings list used. The tabbed
// Settings screen has ~150px of vertical room per tab (320x240 minus the
// 40px header and 40px tab bar) and several tabs need 4-5 rows in that
// space, so every row has to give up the second line. valueObj gets the
// flex_grow'd remainder of the row and ellipsizes (never wraps) if a value
// like a hostname or URL would otherwise overflow onto a 2nd line.
// handler == nullptr (the default; see declaration) -> a plain display
// row, inert like every other compact row. A non-null handler (Nexus
// 4c522109: "Name" row opening Rename, so a 320x240/150px-tall tab with
// no scrolling doesn't also need a dedicated "Rename device" button row)
// keeps the row clickable and tints the value LCD_ACCENT so it reads as
// tappable, same as a link.
void CardApp::buildSettingsCompactRow(lv_obj_t* parent, const char* label, const char* value, lv_event_cb_t handler) {
    lv_obj_t* row = lv_obj_create(parent);
    lv_obj_set_width(row, lv_pct(100));
    lv_obj_set_height(row, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_all(row, 0, 0);
    lv_obj_set_style_pad_column(row, 6, 0);
    lv_obj_set_style_bg_opa(row, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(row, 0, 0);
    lv_obj_clear_flag(row, LV_OBJ_FLAG_SCROLLABLE);
    if (handler) {
        lv_obj_add_event_cb(row, handler, LV_EVENT_CLICKED, this);
    } else {
        lv_obj_clear_flag(row, LV_OBJ_FLAG_CLICKABLE);
    }

    lv_obj_t* labelObj = lv_label_create(row);
    lv_obj_set_style_text_color(labelObj, LCD_MUTED, 0);
    lv_obj_set_style_text_font(labelObj, &lv_font_montserrat_12, 0);
    lv_label_set_text(labelObj, label);

    lv_obj_t* valueObj = lv_label_create(row);
    lv_obj_set_style_text_color(valueObj, handler ? LCD_ACCENT : LCD_INK, 0);
    lv_obj_set_style_text_font(valueObj, &lv_font_montserrat_12, 0);
    lv_label_set_long_mode(valueObj, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_style_text_align(valueObj, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_set_flex_grow(valueObj, 1);
    lv_label_set_text(valueObj, value);
}

// handler == nullptr -> "coming soon": still visible (so the row's
// existence is discoverable, per Jared's "ship what works, placeholder
// the rest") but dim and inert, no click handler attached.
void CardApp::buildSettingsButtonRow(lv_obj_t* section, const char* label, lv_event_cb_t handler) {
    lv_obj_t* btn = lv_btn_create(section);
    lv_obj_set_width(btn, lv_pct(100));
    lv_obj_set_height(btn, 32);
    if (handler) {
        lv_obj_add_event_cb(btn, handler, LV_EVENT_CLICKED, this);
    } else {
        lv_obj_clear_flag(btn, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_bg_color(btn, LCD_GROUND, 0);
    }
    lv_obj_t* btnLabel = lv_label_create(btn);
    lv_obj_center(btnLabel);
    if (handler) {
        lv_label_set_text(btnLabel, label);
    } else {
        lv_obj_set_style_text_color(btnLabel, LCD_MUTED, 0);
        char buf[48];
        snprintf(buf, sizeof(buf), "%s (coming soon)", label);
        lv_label_set_text(btnLabel, buf);
    }
}

// Nexus ad98fbf6 (Gap #4) / Jared's ask: the same Check-for-update /
// Update-now control in both Settings (DEVICE section) and the header
// connection-detail popup. Builds a status label plus one action button
// into `parent` and points updateRowLabel/updateRowBtn/updateRowBtnLabel at
// them; whichever of the two screens built them most recently is the one
// paintUpdateRow() (called every onTick() while that screen is up) keeps
// live. The two screens are mutually exclusive - Settings replaces `root`
// entirely, the header detail is an overlay only reachable from Grid - so
// there is never a second instance to lose track of.
void CardApp::buildUpdateRow(lv_obj_t* parent) {
    updateRowLabel = lv_label_create(parent);
    lv_obj_set_style_text_color(updateRowLabel, LCD_MUTED, 0);
    lv_label_set_long_mode(updateRowLabel, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_width(updateRowLabel, lv_pct(100));

    updateRowBtn = lv_btn_create(parent);
    lv_obj_set_width(updateRowBtn, lv_pct(100));
    lv_obj_set_height(updateRowBtn, 32);
    lv_obj_add_event_cb(updateRowBtn, updateRowClickedHandler, LV_EVENT_CLICKED, this);
    updateRowBtnLabel = lv_label_create(updateRowBtn);
    lv_obj_center(updateRowBtnLabel);

    paintUpdateRow();
}

// Repaints updateRowLabel/updateRowBtn/updateRowBtnLabel from OtaWorker's
// current state. Called right after buildUpdateRow() and again every
// onTick() the host screen is up, so a check kicked off from the OTHER
// screen (or the periodic 6h one) still shows up here once it completes,
// without this screen having to be rebuilt from scratch.
void CardApp::paintUpdateRow() {
    if (!updateRowLabel || !updateRowBtn || !updateRowBtnLabel) return;

    if (OtaWorker::checkInFlight()) {
        lv_label_set_text(updateRowLabel, "Checking for updates...");
        lv_obj_set_style_text_color(updateRowLabel, LCD_MUTED, 0);
        lv_label_set_text(updateRowBtnLabel, "Checking...");
        lv_obj_clear_flag(updateRowBtn, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_bg_color(updateRowBtn, LCD_GROUND, 0);
        return;
    }

    lv_obj_add_flag(updateRowBtn, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(updateRowBtn, LCD_ACCENT, 0);

    String available;
    char buf[48];
    if (OtaWorker::availableVersion(available)) {
        snprintf(buf, sizeof(buf), "Update available: v%s", available.c_str());
        lv_label_set_text(updateRowLabel, buf);
        lv_obj_set_style_text_color(updateRowLabel, LCD_WARN, 0);
        snprintf(buf, sizeof(buf), "Update now (v%s)", available.c_str());
        lv_label_set_text(updateRowBtnLabel, buf);
    } else {
        snprintf(buf, sizeof(buf), "Up to date (v%s)", BADGE_VERSION);
        lv_label_set_text(updateRowLabel, buf);
        lv_obj_set_style_text_color(updateRowLabel, LCD_MUTED, 0);
        lv_label_set_text(updateRowBtnLabel, "Check for update");
    }
}

void CardApp::updateRowClickedHandler(lv_event_t* e) {
    CardApp* self = static_cast<CardApp*>(lv_event_get_user_data(e));
    if (!self) return;
    self->noteActivity();

    String available;
    if (OtaWorker::availableVersion(available)) {
        // Button currently reads "Update now vX" - ticket: "Install on a
        // tap." This blocks (full-screen raw-TFT takeover, same as
        // checkOTASync()'s download/flash) and almost always ends in
        // ESP.restart(); the one path that returns is a failed download,
        // which leaves the panel showing OTA's raw error screen instead of
        // this LVGL one until something repaints it.
        OTA::installUpdate(available);
        lv_obj_invalidate(lv_screen_active());
        return;
    }

    if (OtaWorker::requestCheckNow()) {
        self->paintUpdateRow(); // flip to "Checking..." immediately rather than waiting for the next tick
    }
}

void CardApp::buildSettings() {
    // One column-flex container so the header bar and the scrolling list
    // below it actually stack instead of both landing at `root`'s default
    // (0,0) origin — `root` itself has no flex layout of its own (Grid/
    // Detail/Pairing each only ever add ONE direct child to it for this
    // same reason; buildDetail()'s detailContainer is the model this
    // copies).
    lv_obj_t* settingsRoot = lv_obj_create(root);
    lv_obj_set_size(settingsRoot, lv_pct(100), lv_pct(100));
    lv_obj_set_flex_flow(settingsRoot, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_all(settingsRoot, 0, 0);
    lv_obj_set_style_bg_opa(settingsRoot, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(settingsRoot, 0, 0);
    lv_obj_set_style_radius(settingsRoot, 0, 0);
    lv_obj_set_style_shadow_width(settingsRoot, 0, 0);
    lv_obj_clear_flag(settingsRoot, LV_OBJ_FLAG_SCROLLABLE);

    // Header bar: same back-arrow-owns-the-whole-bar chrome as Detail's
    // header (backClickedHandler there, settingsBackClickedHandler here)
    // — one big, stable, always-the-same-spot Back target.
    lv_obj_t* headerBar = lv_obj_create(settingsRoot);
    lv_obj_set_size(headerBar, lv_pct(100), 40);
    lv_obj_set_flex_flow(headerBar, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(headerBar, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_all(headerBar, 6, 0);
    lv_obj_set_style_pad_column(headerBar, 6, 0);
    lv_obj_set_style_bg_color(headerBar, LCD_CELL, 0);
    lv_obj_set_style_bg_opa(headerBar, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(headerBar, 0, 0);
    lv_obj_set_style_radius(headerBar, 0, 0);
    lv_obj_set_style_shadow_width(headerBar, 0, 0);
    lv_obj_clear_flag(headerBar, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(headerBar, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(headerBar, settingsBackClickedHandler, LV_EVENT_CLICKED, this);

    lv_obj_t* backArrow = lv_label_create(headerBar);
    lv_obj_set_style_text_color(backArrow, LCD_INK, 0);
    lv_obj_set_style_text_font(backArrow, &lv_font_montserrat_22, 0);
    lv_label_set_text(backArrow, LV_SYMBOL_LEFT);

    lv_obj_t* title = lv_label_create(headerBar);
    lv_obj_set_style_text_color(title, LCD_INK, 0);
    lv_obj_set_style_text_font(title, &lv_font_montserrat_14, 0);
    lv_label_set_text(title, "Settings");

    // Nexus 02dd5670 (Kevin 2026-11-27: "tab view of settings.. tab by
    // category"; Kevin GO 2026-11-30 on the 4-tab grouping mocked up in
    // tmp/desk-console-settings-tabs-mockup-02dd5670/): Display / Network /
    // Device / Updates replace the single scrolling DEVICE/DISPLAY/
    // CONNECTION/WI-FI/RESET list below. settingsContainer now points at
    // the tabview itself (debugSetSettingsTabForSim() in CardApp.h drives
    // it from sim_main.cpp).
    //
    // Sizing: settingsRoot minus the 40px header leaves 200px; the tab bar
    // takes another 40px (same touch-target height as PAGER_STRIP_H and
    // the header bar — Jared: "tabs must be easy to hit with a finger"),
    // leaving 160px of content per tab. Jared's added requirement ("each
    // tab fits on one 320x240 screen with no scrolling wherever possible")
    // is why every row below is a one-line buildSettingsCompactRow() —
    // the old stacked buildSettingsRow() plus per-section LCD_CELL cards
    // doesn't fit 4-5 rows into 160px, but flat compact rows do.
    lv_obj_t* tabview = lv_tabview_create(settingsRoot);
    lv_obj_set_width(tabview, lv_pct(100));
    lv_obj_set_flex_grow(tabview, 1);
    lv_tabview_set_tab_bar_size(tabview, 40);
    lv_obj_set_style_bg_color(tabview, LCD_GROUND, 0);
    lv_obj_set_style_bg_opa(tabview, LV_OPA_COVER, 0);
    settingsContainer = tabview;

    lv_obj_t* tabBar = lv_tabview_get_tab_bar(tabview);
    lv_obj_set_style_bg_color(tabBar, LCD_CELL, 0);
    lv_obj_set_style_bg_opa(tabBar, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(tabBar, 0, 0);
    // Nexus 83151cc1 (ghost taps from bezel pressure at the panel's outer
    // pixels) added EDGE_MARGIN_PX as a dead zone around the grid's corner
    // tiles; the tab bar is just as edge-to-edge (4 tabs filling 320px
    // flush to both sides), so the leftmost/rightmost tab buttons get the
    // same inset instead of touching the physical edge. The bar's own
    // background still runs full width — only the buttons sit inset — so
    // this costs nothing visually.
    lv_obj_set_style_pad_left(tabBar, EDGE_MARGIN_PX, 0);
    lv_obj_set_style_pad_right(tabBar, EDGE_MARGIN_PX, 0);

    lv_obj_t* tabDisplay = lv_tabview_add_tab(tabview, "Display");
    lv_obj_t* tabNetwork = lv_tabview_add_tab(tabview, "Network");
    lv_obj_t* tabDevice = lv_tabview_add_tab(tabview, "Device");
    lv_obj_t* tabUpdates = lv_tabview_add_tab(tabview, "Updates");
    lv_obj_t* allTabs[4] = {tabDisplay, tabNetwork, tabDevice, tabUpdates};
    for (lv_obj_t* tab : allTabs) {
        lv_obj_set_flex_flow(tab, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_style_pad_all(tab, 8, 0);
        lv_obj_set_style_pad_row(tab, 6, 0);
        lv_obj_set_style_bg_color(tab, LCD_GROUND, 0);
        lv_obj_set_style_bg_opa(tab, LV_OPA_COVER, 0);
        // Every tab is sized to fit without scrolling (see sizing comment
        // above) — clearing SCROLLABLE makes that an assertion, not just
        // an intent: a row added later that doesn't fit clips instead of
        // silently reintroducing a scrollbar.
        lv_obj_clear_flag(tab, LV_OBJ_FLAG_SCROLLABLE);
    }

    // --- Display ---
    // Nexus 5532d64a: both rows open the same Sleep & Display screen
    // (buildSleepSettings()) — same "one shared implementation, two
    // entry points" shape buildUpdateRow() already uses for Settings vs.
    // the header connection-detail popup.
    buildHomeScreenRow(tabDisplay); // Nexus 3844dcbc: first row, Kare's "Home screen"
    buildSettingsButtonRow(tabDisplay, "Brightness", settingsSleepClickedHandler);
    buildSettingsButtonRow(tabDisplay, "Sleep timeout", settingsSleepClickedHandler);
    // Nexus 799184b1: which desktop is running, and go back to the previous
    // one with no PC. Lives on Display (Kevin 12-31: it sat directly above
    // Factory reset on Device, too easy to hit the wrong one).
    {
        char dl[48];
        snprintf(dl, sizeof(dl), "%s (rev %u)", DesktopStore::name(), (unsigned)DesktopStore::revision());
        buildSettingsCompactRow(tabDisplay, "Desktop", dl);
    }
    if (DesktopStore::canGoBack()) buildSettingsButtonRow(tabDisplay, "Go back to previous desktop", desktopGoBackClickedHandler);

    // --- Network (CONNECTION + WI-FI merged — Jared's ticket named this
    // category "Network/Pairing"; splitting the two into separate tabs
    // would waste tab-bar width on a 320px screen for two half-empty tabs) ---
    buildSettingsCompactRow(tabNetwork, "Host", ConnectionStatus::hostIpText().c_str());
    const char* haLine = !HomeAssistantClient::configured() ? "Not configured"
                        : HomeAssistantClient::connected() ? "Connected"
                        : "Configured, not connected";
    buildSettingsCompactRow(tabNetwork, "Home Assistant", haLine);
    buildSettingsButtonRow(tabNetwork, "Re-pair", settingsRepairClickedHandler);
    buildSettingsCompactRow(tabNetwork, "Wi-Fi network", getConnectedWiFiSSID().c_str());
    buildSettingsButtonRow(tabNetwork, "Set up Wi-Fi again", wifiResetupClickedHandler); // 4c522109 section A2

    // --- Device (identity facts, "ABOUT" in the mockup, plus Factory
    // reset — the update row below moves to its own Updates tab) ---
    String ip = getWiFiIPAddress();
    // Nexus 4c522109: was the compile-time BADGE_CODE_NAME constant (same
    // on every unit); now the buyer-settable, NVS-backed DeviceName. Tapping
    // the row itself opens Rename (handler on the compact row, not a
    // separate button row + a "RESET" heading above Factory reset below) --
    // this tab is capped at ~144px of content with SCROLLABLE cleared (see
    // the sizing comment above), and the two extra rows didn't fit: Factory
    // reset was clipping off the bottom of the panel.
    buildSettingsCompactRow(tabDevice, "Name", DeviceName::get().c_str(), renameClickedHandler);
    buildSettingsCompactRow(tabDevice, "IP", ip.c_str());
    buildSettingsCompactRow(tabDevice, "Firmware", "v" BADGE_VERSION);
    char cfgBuf[48];
    snprintf(cfgBuf, sizeof(cfgBuf), "http://%s/", ip.c_str());
    buildSettingsCompactRow(tabDevice, "Config page", cfgBuf);
    buildSettingsButtonRow(tabDevice, "Factory reset", factoryResetClickedHandler); // 4c522109 section C

    // --- Updates (Jared's ticket names "Updates (OTA)" as its own
    // category explicitly; pulled out of Device) ---
    buildUpdateRow(tabUpdates); // Nexus ad98fbf6
}

void CardApp::settingsBackClickedHandler(lv_event_t* e) {
    CardApp* self = static_cast<CardApp*>(lv_event_get_user_data(e));
    if (!self) return;
    // Nexus 3844dcbc: Back goes to the chosen home screen (the TV Room remote
    // when that is the home screen, the tile grid otherwise).
    if (AppManager::homeScreen() == RoomRemoteCore::HomeScreen::TvRoom) AppManager::showHome();
    else self->showGrid();
}

void CardApp::settingsRepairClickedHandler(lv_event_t* e) {
    CardApp* self = static_cast<CardApp*>(lv_event_get_user_data(e));
    if (!self) return;
    self->noteActivity();
    self->pairingReturnsToSettings = true;
    self->showPairing();
}

// ---------------------------------------------------------------------
// Home screen (Nexus 3844dcbc). One row in Settings > Display that shows
// which screen the console starts on, and a Change button that opens a
// two-choice page. Classic tiles is today's layout, untouched: choosing it
// only flips one stored value, so the way back is always one tap away and
// needs no Home Assistant, no computer.
// ---------------------------------------------------------------------
void CardApp::buildHomeScreenRow(lv_obj_t* parent) {
    lv_obj_t* row = lv_obj_create(parent);
    lv_obj_set_width(row, lv_pct(100));
    lv_obj_set_height(row, 46);
    lv_obj_set_style_pad_all(row, 6, 0);
    lv_obj_set_style_bg_color(row, LCD_CELL, 0);
    lv_obj_set_style_bg_opa(row, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(row, 8, 0);
    lv_obj_set_style_border_width(row, 0, 0);
    lv_obj_clear_flag(row, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t* small = lv_label_create(row);
    lv_obj_set_style_text_font(small, &lv_font_montserrat_12, 0);
    lv_obj_set_style_text_color(small, LCD_MUTED, 0);
    lv_label_set_text(small, "Home screen");
    lv_obj_align(small, LV_ALIGN_TOP_LEFT, 0, 0);

    lv_obj_t* value = lv_label_create(row);
    lv_obj_set_style_text_font(value, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(value, LCD_INK, 0);
    lv_label_set_text(value, RoomRemoteCore::homeScreenLabel(AppManager::homeScreen()));
    lv_obj_align(value, LV_ALIGN_BOTTOM_LEFT, 0, 0);

    lv_obj_t* btn = lv_btn_create(row);
    lv_obj_set_size(btn, 88, 32);
    lv_obj_align(btn, LV_ALIGN_RIGHT_MID, 0, 0);
    lv_obj_add_event_cb(btn, settingsHomeChangeClickedHandler, LV_EVENT_CLICKED, this);
    lv_obj_t* btnLabel = lv_label_create(btn);
    lv_label_set_text(btnLabel, "Change");
    lv_obj_center(btnLabel);
}

void CardApp::settingsHomeChangeClickedHandler(lv_event_t* e) {
    CardApp* self = static_cast<CardApp*>(lv_event_get_user_data(e));
    if (self) self->showHomePicker();
}

void CardApp::showHomePicker() {
    if (!root) return;
    mode = Mode::HomePicker;
    lv_obj_clean(root);
    settingsContainer = nullptr;
    noteActivity();
    homePicker.build(root, AppManager::homeScreen(), homePickerChosen, homePickerBack, this);
}

void CardApp::homePickerChosen(RoomRemoteCore::HomeScreen choice, void* user) {
    CardApp* self = static_cast<CardApp*>(user);
    if (!self) return;
    AppManager::setHomeScreen(choice); // applies at once: the next Back / reboot lands on it
    self->homePicker.setCurrent(choice);
}

void CardApp::homePickerBack(void* user) {
    CardApp* self = static_cast<CardApp*>(user);
    if (!self) return;
    self->homePicker.destroy();
    self->showSettings();
}

void CardApp::settingsSleepClickedHandler(lv_event_t* e) {
    CardApp* self = static_cast<CardApp*>(lv_event_get_user_data(e));
    if (self) self->showSleepSettings();
}

// ---------------------------------------------------------------------
// Sleep & Display (Nexus 5532d64a — Kevin: "It should also have a sleep
// mode.. right.. that is settable.. screen goes dark.."). Brightness
// slider, the six-step idle timeout picker, and the overnight schedule —
// every setting SleepManager owns, live here and in the /sleep-config
// HTTP route it registers on the same shared listener (see
// SleepManager.cpp) for whatever ends up on the badge config page side.
// ---------------------------------------------------------------------

void CardApp::buildSleepSettings() {
    lv_obj_t* sleepRoot = lv_obj_create(root);
    lv_obj_set_size(sleepRoot, lv_pct(100), lv_pct(100));
    lv_obj_set_flex_flow(sleepRoot, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_all(sleepRoot, 0, 0);
    lv_obj_set_style_bg_opa(sleepRoot, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(sleepRoot, 0, 0);
    lv_obj_set_style_radius(sleepRoot, 0, 0);
    lv_obj_set_style_shadow_width(sleepRoot, 0, 0);
    lv_obj_clear_flag(sleepRoot, LV_OBJ_FLAG_SCROLLABLE);

    // Same back-arrow-owns-the-whole-bar header chrome as Settings/Detail.
    lv_obj_t* headerBar = lv_obj_create(sleepRoot);
    lv_obj_set_size(headerBar, lv_pct(100), 40);
    lv_obj_set_flex_flow(headerBar, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(headerBar, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_all(headerBar, 6, 0);
    lv_obj_set_style_pad_column(headerBar, 6, 0);
    lv_obj_set_style_bg_color(headerBar, LCD_CELL, 0);
    lv_obj_set_style_bg_opa(headerBar, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(headerBar, 0, 0);
    lv_obj_set_style_radius(headerBar, 0, 0);
    lv_obj_set_style_shadow_width(headerBar, 0, 0);
    lv_obj_clear_flag(headerBar, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(headerBar, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(headerBar, sleepBackClickedHandler, LV_EVENT_CLICKED, this);

    lv_obj_t* backArrow = lv_label_create(headerBar);
    lv_obj_set_style_text_color(backArrow, LCD_INK, 0);
    lv_obj_set_style_text_font(backArrow, &lv_font_montserrat_22, 0);
    lv_label_set_text(backArrow, LV_SYMBOL_LEFT);

    lv_obj_t* title = lv_label_create(headerBar);
    lv_obj_set_style_text_color(title, LCD_INK, 0);
    lv_obj_set_style_text_font(title, &lv_font_montserrat_14, 0);
    lv_label_set_text(title, "Sleep & Display");

    sleepContainer = lv_obj_create(sleepRoot);
    lv_obj_set_width(sleepContainer, lv_pct(100));
    lv_obj_set_flex_grow(sleepContainer, 1);
    lv_obj_set_flex_flow(sleepContainer, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_all(sleepContainer, 6, 0);
    lv_obj_set_style_pad_row(sleepContainer, 6, 0);
    lv_obj_set_style_bg_color(sleepContainer, LCD_GROUND, 0);
    lv_obj_set_style_bg_opa(sleepContainer, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(sleepContainer, 0, 0);
    lv_obj_set_style_radius(sleepContainer, 0, 0);
    lv_obj_set_style_shadow_width(sleepContainer, 0, 0);

    // --- Screen mode (Nexus 5dfe58df) ---
    lv_obj_t* modeSection = buildSettingsSection(sleepContainer, "SCREEN");
    sleepModeDropdown = lv_dropdown_create(modeSection);
    lv_obj_set_width(sleepModeDropdown, lv_pct(100));
    lv_dropdown_set_options(sleepModeDropdown, "Always on\nTimeout\nSchedule");
    lv_obj_add_event_cb(sleepModeDropdown, sleepModeChangedHandler, LV_EVENT_VALUE_CHANGED, this);

    // --- Brightness ---
    lv_obj_t* brightness = buildSettingsSection(sleepContainer, "BRIGHTNESS");
    lv_obj_t* brightnessRow = lv_obj_create(brightness);
    lv_obj_set_width(brightnessRow, lv_pct(100));
    lv_obj_set_height(brightnessRow, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(brightnessRow, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(brightnessRow, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_all(brightnessRow, 0, 0);
    lv_obj_set_style_pad_column(brightnessRow, 16, 0);
    lv_obj_set_style_bg_opa(brightnessRow, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(brightnessRow, 0, 0);
    lv_obj_clear_flag(brightnessRow, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(brightnessRow, LV_OBJ_FLAG_CLICKABLE);

    sleepBrightnessSlider = lv_slider_create(brightnessRow);
    lv_obj_set_width(sleepBrightnessSlider, 140);
    lv_slider_set_range(sleepBrightnessSlider, 1, 100);
    lv_slider_set_value(sleepBrightnessSlider, SleepManager::brightnessPercent(), LV_ANIM_OFF);
    lv_obj_add_event_cb(sleepBrightnessSlider, sleepBrightnessChangedHandler, LV_EVENT_VALUE_CHANGED, this);
    lv_obj_add_event_cb(sleepBrightnessSlider, sleepBrightnessReleasedHandler, LV_EVENT_RELEASED, this);

    sleepBrightnessValueLabel = lv_label_create(brightnessRow);
    lv_obj_set_style_text_color(sleepBrightnessValueLabel, LCD_INK, 0);
    char pctBuf[8];
    snprintf(pctBuf, sizeof(pctBuf), "%u%%", SleepManager::brightnessPercent());
    lv_label_set_text(sleepBrightnessValueLabel, pctBuf);

    // --- Sleep timeout --- always shown now (Nexus 5dfe58df follow-up):
    // the night window applies in every mode, and this is how long a
    // night wake-tap stays lit before it goes dark again, so it matters
    // even in Mode::AlwaysOn now. It's still ignored for DAYTIME dimming
    // in AlwaysOn/Schedule — see refreshSleepSettingsStyles()'s label, not
    // its visibility.
    sleepTimeoutSection = buildSettingsSection(sleepContainer, "SLEEP TIMEOUT");
    sleepTimeoutDropdown = lv_dropdown_create(sleepTimeoutSection);
    lv_obj_set_width(sleepTimeoutDropdown, lv_pct(100));
    lv_dropdown_set_options(sleepTimeoutDropdown, "Never\n1 min\n5 min\n15 min\n30 min\n60 min");
    lv_obj_add_event_cb(sleepTimeoutDropdown, sleepTimeoutChangedHandler, LV_EVENT_VALUE_CHANGED, this);

    // --- Night schedule hours --- Nexus 5dfe58df follow-up: the window
    // these hours define now applies regardless of the mode above, so
    // it's always shown rather than only in Mode::Schedule. Picking
    // Schedule from the mode dropdown is still the quickest way to land
    // here for the first time, but AlwaysOn/Timeout consoles can edit
    // their night hours too now.
    sleepNightSection = buildSettingsSection(sleepContainer, "NIGHT SCHEDULE");

    lv_obj_t* hoursRow = lv_obj_create(sleepNightSection);
    lv_obj_set_width(hoursRow, lv_pct(100));
    lv_obj_set_height(hoursRow, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(hoursRow, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(hoursRow, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_all(hoursRow, 0, 0);
    lv_obj_set_style_pad_column(hoursRow, 6, 0);
    lv_obj_set_style_bg_opa(hoursRow, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(hoursRow, 0, 0);
    lv_obj_clear_flag(hoursRow, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(hoursRow, LV_OBJ_FLAG_CLICKABLE);

    String hourOptions = hourOptionsString(); // lv_dropdown_set_options() copies, safe to reuse for both

    lv_obj_t* fromLabel = lv_label_create(hoursRow);
    lv_obj_set_style_text_color(fromLabel, LCD_MUTED, 0);
    lv_label_set_text(fromLabel, "From");

    sleepNightStartDropdown = lv_dropdown_create(hoursRow);
    lv_obj_set_width(sleepNightStartDropdown, 90);
    lv_dropdown_set_options(sleepNightStartDropdown, hourOptions.c_str());
    lv_obj_add_event_cb(sleepNightStartDropdown, sleepNightChangedHandler, LV_EVENT_VALUE_CHANGED, this);

    lv_obj_t* toLabel = lv_label_create(hoursRow);
    lv_obj_set_style_text_color(toLabel, LCD_MUTED, 0);
    lv_label_set_text(toLabel, "to");

    sleepNightEndDropdown = lv_dropdown_create(hoursRow);
    lv_obj_set_width(sleepNightEndDropdown, 90);
    lv_dropdown_set_options(sleepNightEndDropdown, hourOptions.c_str());
    lv_obj_add_event_cb(sleepNightEndDropdown, sleepNightChangedHandler, LV_EVENT_VALUE_CHANGED, this);

    refreshSleepSettingsStyles(); // sets dropdown/switch selection from SleepManager's loaded state
}

// Called once right after buildSleepSettings() and again every onTick()
// the screen is up (same pattern as paintUpdateRow()) — keeps the widgets
// honest if something changed SleepManager's state out from under this
// screen, e.g. a POST to /sleep-config from the badge config page side.
// Guards the slider on LV_STATE_PRESSED so a live finger-drag never gets
// clobbered by this re-sync.
void CardApp::refreshSleepSettingsStyles() {
    if (!sleepContainer) return;

    SleepManager::Mode mode = SleepManager::mode();

    if (sleepModeDropdown) {
        lv_dropdown_set_selected(sleepModeDropdown, (uint16_t)mode);
    }

    // Nexus 5dfe58df follow-up: both sections are always relevant now —
    // the night window (and the post-tap timeout within it) applies
    // regardless of mode, not just in Mode::Schedule. `mode` is still
    // read above for the dropdown's own selection; nothing below hides on
    // it anymore.
    if (sleepTimeoutSection) lv_obj_clear_flag(sleepTimeoutSection, LV_OBJ_FLAG_HIDDEN);
    if (sleepNightSection) lv_obj_clear_flag(sleepNightSection, LV_OBJ_FLAG_HIDDEN);

    if (sleepBrightnessSlider && !lv_obj_has_state(sleepBrightnessSlider, LV_STATE_PRESSED)) {
        uint8_t pct = SleepManager::brightnessPercent();
        lv_slider_set_value(sleepBrightnessSlider, pct, LV_ANIM_OFF);
        if (sleepBrightnessValueLabel) {
            char buf[8];
            snprintf(buf, sizeof(buf), "%u%%", pct);
            lv_label_set_text(sleepBrightnessValueLabel, buf);
        }
    }

    if (sleepTimeoutDropdown) {
        uint8_t minutes = SleepManager::idleTimeoutMinutes();
        for (size_t i = 0; i < kSleepTimeoutOptionCount; i++) {
            if (kSleepTimeoutOptions[i] == minutes) {
                lv_dropdown_set_selected(sleepTimeoutDropdown, i);
                break;
            }
        }
    }

    if (sleepNightStartDropdown) lv_dropdown_set_selected(sleepNightStartDropdown, SleepManager::nightScheduleStartHour());
    if (sleepNightEndDropdown) lv_dropdown_set_selected(sleepNightEndDropdown, SleepManager::nightScheduleEndHour());
}

void CardApp::sleepModeChangedHandler(lv_event_t* e) {
    CardApp* self = static_cast<CardApp*>(lv_event_get_user_data(e));
    if (!self || !self->sleepModeDropdown) return;
    self->noteActivity();
    uint16_t idx = lv_dropdown_get_selected(self->sleepModeDropdown);
    if (idx <= (uint16_t)SleepManager::Mode::Schedule) {
        SleepManager::setMode((SleepManager::Mode)idx);
    }
    self->refreshSleepSettingsStyles(); // show/hide the Timeout/Night sections immediately
}

void CardApp::sleepBackClickedHandler(lv_event_t* e) {
    CardApp* self = static_cast<CardApp*>(lv_event_get_user_data(e));
    if (self) self->showSettings();
}

// LV_EVENT_VALUE_CHANGED fires on every drag step — live preview only
// (persist=false), so dragging the slider doesn't hammer NVS with a write
// per pixel of travel. sleepBrightnessReleasedHandler below commits once
// the finger lifts.
void CardApp::sleepBrightnessChangedHandler(lv_event_t* e) {
    CardApp* self = static_cast<CardApp*>(lv_event_get_user_data(e));
    if (!self) return;
    self->noteActivity();
    lv_obj_t* slider = static_cast<lv_obj_t*>(lv_event_get_target(e));
    int value = lv_slider_get_value(slider);
    SleepManager::setBrightnessPercent((uint8_t)value, /*persist=*/false);
    if (self->sleepBrightnessValueLabel) {
        char buf[8];
        snprintf(buf, sizeof(buf), "%d%%", value);
        lv_label_set_text(self->sleepBrightnessValueLabel, buf);
    }
}

void CardApp::sleepBrightnessReleasedHandler(lv_event_t* e) {
    CardApp* self = static_cast<CardApp*>(lv_event_get_user_data(e));
    if (!self) return;
    lv_obj_t* slider = static_cast<lv_obj_t*>(lv_event_get_target(e));
    int value = lv_slider_get_value(slider);
    SleepManager::setBrightnessPercent((uint8_t)value, /*persist=*/true);
}

void CardApp::sleepTimeoutChangedHandler(lv_event_t* e) {
    CardApp* self = static_cast<CardApp*>(lv_event_get_user_data(e));
    if (!self || !self->sleepTimeoutDropdown) return;
    self->noteActivity();
    uint16_t idx = lv_dropdown_get_selected(self->sleepTimeoutDropdown);
    if (idx < kSleepTimeoutOptionCount) {
        SleepManager::setIdleTimeoutMinutes(kSleepTimeoutOptions[idx]);
    }
}

// Shared by both hour dropdowns — reads both and writes the whole
// schedule, which is simpler and no less correct than two separate
// partial-update handlers. Always passes enabled=true — Nexus 5dfe58df
// follow-up: the night window applies regardless of mode now, so this
// never needs to flip the mode to make the new hours take effect, but it
// still nudges Schedule mode on if nothing else is selected, same as
// before.
void CardApp::sleepNightChangedHandler(lv_event_t* e) {
    CardApp* self = static_cast<CardApp*>(lv_event_get_user_data(e));
    if (!self) return;
    self->noteActivity();
    if (!self->sleepNightStartDropdown || !self->sleepNightEndDropdown) return;
    uint16_t startIdx = lv_dropdown_get_selected(self->sleepNightStartDropdown);
    uint16_t endIdx = lv_dropdown_get_selected(self->sleepNightEndDropdown);
    SleepManager::setNightSchedule(true, (uint8_t)startIdx, (uint8_t)endIdx);
}

// ---------------------------------------------------------------------
// Device rename (Nexus 4c522109 section B) — lv_textarea + lv_keyboard,
// the same on-device text-entry pattern QA/NameBadge.cpp already proved
// works on this touch panel, rather than inventing a second one.
// ---------------------------------------------------------------------

void CardApp::showRenameOverlay() {
    if (!root || renameOverlay) return;

    renameOverlay = lv_obj_create(root);
    lv_obj_set_size(renameOverlay, lv_pct(100), lv_pct(100));
    lv_obj_set_style_bg_color(renameOverlay, LCD_GROUND, 0);
    lv_obj_set_style_bg_opa(renameOverlay, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(renameOverlay, 0, 0);
    lv_obj_set_style_radius(renameOverlay, 0, 0);
    lv_obj_set_flex_flow(renameOverlay, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_all(renameOverlay, 8, 0);
    lv_obj_set_style_pad_row(renameOverlay, 6, 0);
    lv_obj_clear_flag(renameOverlay, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t* label = lv_label_create(renameOverlay);
    lv_obj_set_style_text_color(label, LCD_MUTED, 0);
    lv_obj_set_style_text_font(label, &lv_font_montserrat_12, 0);
    lv_label_set_text(label, "Device name");

    renameTextarea = lv_textarea_create(renameOverlay);
    lv_textarea_set_one_line(renameTextarea, true);
    lv_textarea_set_max_length(renameTextarea, DeviceName::MAX_LEN);
    lv_textarea_set_text(renameTextarea, DeviceName::get().c_str());
    lv_obj_set_width(renameTextarea, lv_pct(100));

    lv_obj_t* row = lv_obj_create(renameOverlay);
    lv_obj_set_size(row, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(row, 8, 0);
    lv_obj_set_style_bg_opa(row, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(row, 0, 0);
    lv_obj_clear_flag(row, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t* cancelBtn = lv_btn_create(row);
    lv_obj_set_flex_grow(cancelBtn, 1);
    lv_obj_add_event_cb(cancelBtn, renameCancelHandler, LV_EVENT_CLICKED, this);
    lv_obj_t* cancelLabel = lv_label_create(cancelBtn);
    lv_obj_center(cancelLabel);
    lv_label_set_text(cancelLabel, "Cancel");

    lv_obj_t* saveBtn = lv_btn_create(row);
    lv_obj_set_flex_grow(saveBtn, 1);
    lv_obj_set_style_bg_color(saveBtn, LCD_ACCENT, 0);
    lv_obj_add_event_cb(saveBtn, renameSaveHandler, LV_EVENT_CLICKED, this);
    lv_obj_t* saveLabel = lv_label_create(saveBtn);
    lv_obj_center(saveLabel);
    lv_label_set_text(saveLabel, "Save");

    lv_obj_t* keyboard = lv_keyboard_create(renameOverlay);
    lv_keyboard_set_textarea(keyboard, renameTextarea);
    lv_obj_set_flex_grow(keyboard, 1);
}

void CardApp::hideRenameOverlay() {
    if (renameOverlay) {
        lv_obj_del(renameOverlay);
        renameOverlay = nullptr;
        renameTextarea = nullptr;
    }
}

void CardApp::renameClickedHandler(lv_event_t* e) {
    CardApp* self = static_cast<CardApp*>(lv_event_get_user_data(e));
    if (!self) return;
    self->noteActivity();
    self->showRenameOverlay();
}

void CardApp::renameSaveHandler(lv_event_t* e) {
    CardApp* self = static_cast<CardApp*>(lv_event_get_user_data(e));
    if (!self || !self->renameTextarea) return;
    String name = lv_textarea_get_text(self->renameTextarea);
    self->hideRenameOverlay();
    if (DeviceName::setAndPersist(name)) {
        Mdns::restart();
        self->showSettings(); // rebuild so the Name/Config-page rows reflect the new value
    }
}

void CardApp::renameCancelHandler(lv_event_t* e) {
    CardApp* self = static_cast<CardApp*>(lv_event_get_user_data(e));
    if (self) self->hideRenameOverlay();
}

// ---------------------------------------------------------------------
// Generic Yes/No confirm overlay (Nexus 4c522109) — same chrome as
// showNewCodeConfirm() above, parameterized so "Set up Wi-Fi again" and
// "Factory reset" don't each need their own modal-building code.
// ---------------------------------------------------------------------

void CardApp::showConfirmOverlay(const char* message, const char* confirmLabel, lv_color_t confirmColor, lv_event_cb_t yesHandler) {
    if (!root || confirmOverlay) return;

    confirmOverlay = lv_obj_create(root);
    lv_obj_set_size(confirmOverlay, lv_pct(100), lv_pct(100));
    lv_obj_set_style_bg_color(confirmOverlay, LCD_GROUND, 0);
    lv_obj_set_style_bg_opa(confirmOverlay, LV_OPA_80, 0);
    lv_obj_set_style_border_width(confirmOverlay, 0, 0);
    lv_obj_set_style_radius(confirmOverlay, 0, 0);

    lv_obj_t* box = lv_obj_create(confirmOverlay);
    lv_obj_set_size(box, lv_pct(85), LV_SIZE_CONTENT);
    lv_obj_center(box);
    lv_obj_set_flex_flow(box, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_all(box, 8, 0);
    lv_obj_set_style_bg_color(box, LCD_CELL, 0);
    lv_obj_set_style_bg_opa(box, LV_OPA_COVER, 0);

    lv_obj_t* msg = lv_label_create(box);
    lv_obj_set_style_text_color(msg, LCD_INK, 0);
    lv_label_set_long_mode(msg, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_width(msg, lv_pct(100));
    lv_label_set_text(msg, message);

    lv_obj_t* row = lv_obj_create(box);
    lv_obj_set_size(row, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_top(row, 8, 0);
    lv_obj_set_style_pad_column(row, 8, 0);
    lv_obj_set_style_bg_opa(row, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(row, 0, 0);

    lv_obj_t* cancelBtn = lv_btn_create(row);
    lv_obj_set_flex_grow(cancelBtn, 1);
    lv_obj_add_event_cb(cancelBtn, confirmOverlayCancelHandler, LV_EVENT_CLICKED, this);
    lv_obj_t* cancelLabel = lv_label_create(cancelBtn);
    lv_obj_center(cancelLabel);
    lv_label_set_text(cancelLabel, "Cancel");

    lv_obj_t* yesBtn = lv_btn_create(row);
    lv_obj_set_flex_grow(yesBtn, 1);
    lv_obj_set_style_bg_color(yesBtn, confirmColor, 0);
    lv_obj_add_event_cb(yesBtn, yesHandler, LV_EVENT_CLICKED, this);
    lv_obj_t* yesLabelObj = lv_label_create(yesBtn);
    lv_obj_center(yesLabelObj);
    lv_label_set_text(yesLabelObj, confirmLabel);
}

void CardApp::hideConfirmOverlay() {
    if (confirmOverlay) {
        lv_obj_del(confirmOverlay);
        confirmOverlay = nullptr;
    }
}

void CardApp::confirmOverlayCancelHandler(lv_event_t* e) {
    CardApp* self = static_cast<CardApp*>(lv_event_get_user_data(e));
    if (self) self->hideConfirmOverlay();
}

// ---------------------------------------------------------------------
// Wi-Fi re-setup (Nexus 4c522109 section A2) — for when the old network is
// gone for good (moved house, router replaced), not just renamed/changed
// (that's the host-initiated path, WiFiChangeManager.h).
// ---------------------------------------------------------------------

void CardApp::wifiResetupClickedHandler(lv_event_t* e) {
    CardApp* self = static_cast<CardApp*>(lv_event_get_user_data(e));
    if (!self) return;
    self->noteActivity();
    self->showConfirmOverlay(
        "Set up Wi-Fi again? This opens the first-run setup network. "
        "Your paired host stays paired - no re-pair needed.",
        "Set up Wi-Fi", LCD_ACCENT, wifiResetupConfirmedHandler);
}

void CardApp::wifiResetupConfirmedHandler(lv_event_t* e) {
    CardApp* self = static_cast<CardApp*>(lv_event_get_user_data(e));
    if (!self) return;
    self->hideConfirmOverlay();
    // Takes over the screen the same way the first-run portal already does
    // (raw TFT draw, infinite serve loop until new credentials are
    // submitted and the badge reboots itself) — see WiFiProvisioning.h.
    // AuthToken's NVS namespace is untouched by this call, so the pairing
    // token (and whatever host is paired against it) survives.
    WiFiProvisioning::reopenSetupPortal();
}

// ---------------------------------------------------------------------
// Factory reset (Nexus 4c522109 section C)
// ---------------------------------------------------------------------

void CardApp::factoryResetClickedHandler(lv_event_t* e) {
    CardApp* self = static_cast<CardApp*>(lv_event_get_user_data(e));
    if (!self) return;
    self->noteActivity();
    self->showConfirmOverlay(
        "Factory reset? This erases Wi-Fi, the device name, pairing, and "
        "all cards, then restarts into first-run setup. This can't be undone.",
        "Factory reset", LCD_ERR, factoryResetConfirmedHandler);
}

// Go back to the previous desktop (Nexus 799184b1), same operation as POST /desktop/rollback.
void CardApp::desktopGoBackClickedHandler(lv_event_t* e) {
    CardApp* self = static_cast<CardApp*>(lv_event_get_user_data(e));
    if (!self) return;
    self->noteActivity();
    self->showConfirmOverlay(
        "Go back to the previous desktop? The current one is kept as the one to go back to.",
        "Go back", LCD_ERR, desktopGoBackConfirmedHandler);
}

void CardApp::desktopGoBackConfirmedHandler(lv_event_t* e) {
    CardApp* self = static_cast<CardApp*>(lv_event_get_user_data(e));
    if (!self) return;
    self->hideConfirmOverlay();
    DesktopStore::goBack();
    self->showSettings(); // rebuild so the row reflects the new state
}

void CardApp::factoryResetConfirmedHandler(lv_event_t* e) {
    CardApp* self = static_cast<CardApp*>(lv_event_get_user_data(e));
    if (!self) return;
    self->hideConfirmOverlay();
    CardStore::clear();
    WiFiProvisioning::clearPersisted();
    DeviceName::clearPersisted();
    HomeAssistantClient::clearPersisted();
    FeedClient::clearPersisted();
    RoomRemoteLink::clearPersisted();                           // Nexus 3844dcbc
    AppManager::setHomeScreen(RoomRemoteCore::HomeScreen::Classic);
    AuthToken::factoryReset();
    delay(300);
    ESP.restart();
}

// ---------------------------------------------------------------------
// Lifecycle / input
// ---------------------------------------------------------------------

void CardApp::onTick() {
    if (!root) return; // not the active app

    // Nexus de310768: drain every tick regardless of mode, so the result
    // queue never backs up just because the user navigated away from the
    // screen that sent the tap — see applyActionResult()'s own comment for
    // why it's still mode-gated internally.
    ActionWorker::Result result;
    while (ActionWorker::poll(result)) applyActionResult(result);

    if (mode == Mode::Grid) {
        if (uiVersion() != lastSeenVersion) {
            lv_obj_clean(root);
            // Nexus ae06dfe9 (Codex PR #20 P1): lv_obj_clean() above deletes
            // the header connection-detail popup (and its update-row
            // controls) if it was open, but buildGrid() never rebuilds
            // that popup — only connDotClickedHandler() does, on tap. Left
            // alone these would dangle, and the very next tick's
            // `if (connDetailOverlay) paintUpdateRow();` below would write
            // through freed LVGL objects.
            connDetailOverlay = nullptr;
            updateRowLabel = nullptr;
            updateRowBtn = nullptr;
            updateRowBtnLabel = nullptr;
            buildGrid();
        } else {
            refreshHeaderStyles();
            refreshGridStyles();
            // Nexus ad98fbf6: the header-detail popup's Check-for-update/
            // Update-now row needs the same live refresh Settings gets
            // below — a check it kicked off (or the periodic 6h one)
            // completing while it's still open should flip "Checking..."
            // to a real result without the user having to close and
            // reopen it.
            if (connDetailOverlay) paintUpdateRow();
            // Nexus 7175f3fc item 1: no forward auto-rotate any more — only
            // ever moves itself back to page 1 (home) after a stretch of no
            // touch at all, never forward onto a page nobody asked to see.
            if (currentPage != 0 && (millis() - lastActivityMs) > RETURN_TO_HOME_MS) {
                goToPage(0);
            }
        }
    } else if (mode == Mode::Detail) {
        if (uiVersion() != lastSeenVersion) {
            lastSeenVersion = uiVersion();
            int freshIndex = CardStore::indexOfId(detailCardId);
            if (freshIndex < 0) {
                // Evicted or removed out from under the open detail view —
                // nothing left to show or act on.
                showGrid();
                return;
            }
            if (freshIndex != detailIndex) {
                // Same card, different slot (or a different card now sits
                // at the old slot) — rebuild against the real one so the
                // title/value/action control and detailIndex agree again.
                showDetailFor(freshIndex);
                return;
            }
        }
        refreshDetailStyles();
    } else if (mode == Mode::Pairing) {
        if (!confirmOverlay) {
            refreshPairingStyles();
            if (pairSuccessShown && (millis() - pairSuccessAtMs) >= PAIR_SUCCESS_MS) {
                if (pairingReturnsToSettings) showSettings();
                else showGrid();
            }
        }
    } else if (mode == Mode::Settings) {
        // Nexus ad98fbf6: Settings' own Check-for-update/Update-now row
        // needs the same live refresh as above, for the same reason.
        paintUpdateRow();
    } else if (mode == Mode::Sleep) {
        refreshSleepSettingsStyles();
    }
}

bool CardApp::onEncoderTurn(int direction) {
    // Secondary input: in Grid mode, page the tile grid (if there's more
    // than one page); in Detail mode, cycle to the next/previous card
    // without returning to Grid first. Pairing doesn't consume it.
    if (mode == Mode::Grid) {
        int encOrder[CardStore::MAX_CARDS];
        size_t n = visibleIndices(encOrder);
        size_t pageCount = n == 0 ? 1 : (n + TILES_PER_PAGE - 1) / TILES_PER_PAGE;
        if (pageCount <= 1) return false;
        goToPage(currentPage + direction);
        return true;
    }
    if (mode != Mode::Detail) return false;
    stepDetail(direction);
    return true;
}

void CardApp::tileClickedHandler(lv_event_t* e) {
    Tile* tile = static_cast<Tile*>(lv_event_get_user_data(e));
    if (tile && tile->owner) tile->owner->onTileTapped(*tile);
}

void CardApp::gridGestureHandler(lv_event_t* e) {
    CardApp* self = static_cast<CardApp*>(lv_event_get_user_data(e));
    if (!self) return;
    lv_indev_t* indev = lv_indev_active();
    if (!indev) return;
    // The finger moved far enough to count as a swipe, not a tap — whatever
    // tile the touch started on must not also register as tapped once it's
    // released (item 3). Set unconditionally, before the direction check,
    // so an accidental vertical gesture suppresses the tap too.
    self->gestureSuppressesTap = true;
    lv_dir_t dir = lv_indev_get_gesture_dir(indev);
    if (dir == LV_DIR_LEFT) self->goToPage(self->currentPage + 1);
    else if (dir == LV_DIR_RIGHT) self->goToPage(self->currentPage - 1);
}

// LV_EVENT_PRESSED on gridArea and every tile — the start of a brand new
// touch, before LVGL has had a chance to decide whether it's a tap or a
// swipe. Clearing the suppress flag here (rather than only where it's
// consumed) means a gesture with no matching tile tap afterward — e.g. one
// that started on empty grid padding — can never leak into suppressing an
// unrelated, later tap.
void CardApp::gridTouchStartHandler(lv_event_t* e) {
    CardApp* self = static_cast<CardApp*>(lv_event_get_user_data(e));
    if (!self) return;
    self->gestureSuppressesTap = false;

    // Nexus 83151cc1: record where/when this brand new touch started, for
    // onTileTapped()'s edge/dwell/debounce gate and for /touch-log - the
    // only point in the whole tap pipeline where the ORIGINAL down point is
    // still known (by the time CLICKED fires, lv_indev only has the
    // release point).
    lv_indev_t* indev = lv_indev_active();
    lv_point_t p{-1, -1};
    if (indev) lv_indev_get_point(indev, &p);
    self->pressStartPoint = p;
    self->pressStartMs = millis();
    TouchLog::recordDown(p.x, p.y);
}

// The big bottom-strip tap target (item 1): right half of the panel ->
// next page, left half -> previous, same wrap-around goToPage() swipe and
// the rotary encoder already use. The strip spans the full 320px panel
// width with no offset, so comparing the raw touch x against its midpoint
// needs no coordinate translation.
void CardApp::pagerStripClickedHandler(lv_event_t* e) {
    CardApp* self = static_cast<CardApp*>(lv_event_get_user_data(e));
    if (!self) return;
    lv_indev_t* indev = lv_indev_active();
    if (!indev) return;
    lv_point_t p;
    lv_indev_get_point(indev, &p);
    if (p.x >= PANEL_W / 2) self->goToPage(self->currentPage + 1);
    else self->goToPage(self->currentPage - 1);
}

void CardApp::detailGestureHandler(lv_event_t* e) {
    CardApp* self = static_cast<CardApp*>(lv_event_get_user_data(e));
    if (!self) return;
    lv_indev_t* indev = lv_indev_active();
    if (!indev) return;
    lv_dir_t dir = lv_indev_get_gesture_dir(indev);
    if (dir == LV_DIR_LEFT) self->stepDetail(1);
    else if (dir == LV_DIR_RIGHT) self->stepDetail(-1);
}

void CardApp::backClickedHandler(lv_event_t* e) {
    CardApp* self = static_cast<CardApp*>(lv_event_get_user_data(e));
    if (self) self->showGrid();
}

// Nexus 474052c6 (replacing the header's "Pair"/gear button, Nexus
// b72414ab's logic carried over unchanged): unpaired, the whole center
// tile is still the first-run "Pair" entry point — straight into Pairing.
// Once paired, it's the gear's old job, Settings; Re-pair still lives
// inside Settings (settingsRepairClickedHandler), it's just no longer the
// only way in. gestureSuppressesTap guards this the same way it guards
// onTileTapped() — a swipe that starts on the center tile must not also
// register as a tap on it.
void CardApp::centerTileClickedHandler(lv_event_t* e) {
    CardApp* self = static_cast<CardApp*>(lv_event_get_user_data(e));
    if (!self) return;
    // Nexus 83151cc1: finalize the TouchLog entry gridTouchStartHandler()
    // opened for this press — the center tile has no action gate of its
    // own (no HA call lives behind it), but leaving its recordDown()
    // unmatched would bleed into whichever grid tile's tap comes next.
    lv_indev_t* indev = lv_indev_active();
    lv_point_t p{-1, -1};
    if (indev) lv_indev_get_point(indev, &p);
    if (self->gestureSuppressesTap) {
        self->gestureSuppressesTap = false;
        TouchLog::recordOutcome(p.x, p.y, -1, "", TouchLog::Outcome::GestureSwipe);
        return;
    }
    TouchLog::recordOutcome(p.x, p.y, -1, "", TouchLog::Outcome::Accepted);
    self->noteActivity();
    if (self->isPaired()) {
        self->showSettings();
    } else {
        self->pairingReturnsToSettings = false;
        self->showPairing();
    }
}

void CardApp::connIndicatorClickedHandler(lv_event_t* e) {
    CardApp* self = static_cast<CardApp*>(lv_event_get_user_data(e));
    if (self) {
        self->noteActivity();
        self->showConnDetail();
    }
}

void CardApp::connDetailDismissHandler(lv_event_t* e) {
    CardApp* self = static_cast<CardApp*>(lv_event_get_user_data(e));
    if (self) self->hideConnDetail();
}

void CardApp::pairingBackClickedHandler(lv_event_t* e) {
    CardApp* self = static_cast<CardApp*>(lv_event_get_user_data(e));
    if (!self) return;
    if (self->pairingReturnsToSettings) self->showSettings();
    else self->showGrid();
}

void CardApp::newCodeClickedHandler(lv_event_t* e) {
    CardApp* self = static_cast<CardApp*>(lv_event_get_user_data(e));
    if (self) self->showNewCodeConfirm();
}

void CardApp::confirmNewCodeYesHandler(lv_event_t* e) {
    CardApp* self = static_cast<CardApp*>(lv_event_get_user_data(e));
    if (!self) return;
    AuthToken::generatePairCode();
    self->hideNewCodeConfirm();
    self->refreshPairingStyles();
}

void CardApp::confirmNewCodeNoHandler(lv_event_t* e) {
    CardApp* self = static_cast<CardApp*>(lv_event_get_user_data(e));
    if (self) self->hideNewCodeConfirm();
}

// Nexus de310768: same fix as runButtonAction() — hand the tap to
// ActionWorker and return immediately instead of blocking the UI task on
// the HTTP round trip. "sending..." paints now and stays until
// applyActionResult() replaces it with "sent"/"failed to reach host".
void CardApp::actionClickedHandler(lv_event_t* e) {
    CardApp* self = static_cast<CardApp*>(lv_event_get_user_data(e));
    if (!self || self->detailIndex < 0 || !self->detailActionStatus) return;
    const CardStore::Card* card = CardStore::at(self->detailIndex);
    if (!card) return;

    lv_label_set_text(self->detailActionStatus, "sending...");
    lv_obj_set_style_text_color(self->detailActionStatus, LCD_MUTED, 0);
    strncpy(self->detailActionPendingCardId, card->id, CardStore::Card::ID_LEN - 1);
    self->detailActionPendingCardId[CardStore::Card::ID_LEN - 1] = '\0';
    self->detailActionPendingSinceMs = millis();
    if (!ActionWorker::submit(card->id)) {
        self->detailActionPendingCardId[0] = '\0';
        lv_label_set_text(self->detailActionStatus, "failed to reach host");
        lv_obj_set_style_text_color(self->detailActionStatus, LCD_ERR, 0);
    }
}
