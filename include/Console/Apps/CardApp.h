#pragma once
#include "Console/IApp.h"
#include "Console/CardStore.h"
#include "Console/ActionWorker.h"
#include "Console/HomeScreenPickerView.h"

// The one generic renderer for whatever cards the host has pushed to
// /cards (or the deprecated /usage, folded into a card — see
// UsageServer.h). Replaces TokenMeterApp (Nexus 7c9c1a15): the badge no
// longer has a per-feed app, it has one app that draws CardStore's
// contents, feed-agnostic.
//
// Nexus 4ea60fad (Kevin-approved mockups, 2026-11-25): the list-of-rows
// home screen is replaced by a Stream-Deck-style tile grid. Nexus 474052c6
// (2026-11-28, "only 6 cards per screen"/Kevin's "I liked the 3x3"): the
// grid grew to 3x3, full screen, no header bar — the center cell is now the
// clock + pairing/connection status (buildCenterTile()), so it's 8 card
// tiles per page, not 9. Three screens, all built by this one class:
//
//   Grid    (home) — up to 8 tiles per page (plus the fixed center cell),
//                    sorted by `order`; extra cards page (swipe,
//                    auto-rotate, or the rotary encoder where present).
//                    Empty slots on the last page render as dim
//                    placeholders rather than gaps, so the grid shape
//                    never changes. An info-type tile tap drills into
//                    Detail; a button-type tile tap runs its action right
//                    on the tile (pressed -> success/fail), no detail
//                    detour — see runButtonAction(). This is what's active
//                    on onEnter(); no-cards-yet renders the same grid with
//                    8 placeholder tiles (Nexus 474052c6 round 2 — the
//                    "No cards yet" text page wasn't the 3x3 Kevin approved).
//   Detail         — a single card, larger: header bar (back arrow, icon,
//                    title), big value, subtitle, a bigger sparkline, and
//                    an "Updated Xm ago" / "n/N" footer. The rotary
//                    encoder and swipe both cycle to the next/previous
//                    card without returning to Grid first. A
//                    CardStore::CardType::Button card reached this way
//                    (only possible via encoder-cycling past one) still
//                    gets the original tappable "Tap to run" control —
//                    see actionClickedHandler().
//   Pairing        — Nexus 2f45b023, unchanged in spirit: reached by
//                    tapping the center tile before the badge has ever
//                    been paired (Nexus 474052c6 moved this off a
//                    dedicated header "Pair" button, which went away with
//                    the header). Shows the current one-time 6-digit
//                    pairing code (AuthToken::generatePairCode()) large and
//                    grouped, never the raw device token. "New pairing
//                    code" regenerates it behind a confirm step.
//   Settings       — Nexus b72414ab: once a badge HAS been paired, tapping
//                    the center tile opens this instead of jumping
//                    straight back into Pairing ("I thought it would be
//                    something else.." — Kevin). Nexus 02dd5670 (Kevin:
//                    "tab view of settings.. tab by category") replaced
//                    the original single scrolling list with 4 category
//                    tabs — Display, Network (Connection + Wi-Fi merged),
//                    Device (identity info + Factory reset), Updates
//                    (Check for update/Update now, Nexus ad98fbf6). Rows
//                    behind a ticket that hasn't landed yet (brightness
//                    control, Wi-Fi re-setup, sleep timeout, factory
//                    reset) render as inert "coming soon" rows rather than
//                    fake functionality — see buildSettings().
//
// fullScreen() == true (Nexus 4ea60fad): the tile grid is designed edge to
// edge at the panel's full 320x240 — Nexus 474052c6 dropped the reserved
// header bar entirely (Kevin: "I liked the 3x3" — no empty strip under the
// grid), so the center tile is now the grid's own stable, non-floating
// home for Pair/Settings access (Nexus 2f45b023's lesson still holds, just
// inside the grid rather than a header row).
class CardApp : public IApp {
public:
    void onEnter(lv_obj_t* parent) override;
    void onExit() override;
    void onTick() override;
    bool onEncoderTurn(int direction) override;
    bool fullScreen() const override { return true; }
    const char* name() const override { return "Cards"; }

    // Nexus 3844dcbc: AppManager's home-screen switching. showGridFromHome()
    // returns to the tile grid; openSettingsFromHome() is the TV Room remote's
    // gear (Settings, whose Back goes to whichever home screen is chosen).
    void showGridFromHome() { showGrid(); }
    void openSettingsFromHome() { showSettings(); }

#ifdef CARDAPP_SIM_TEST_HOOKS
    // Sim-only (sim/Makefile defines CARDAPP_SIM_TEST_HOOKS; the real
    // firmware build never does, so this never ships): lets
    // sim/sim_main.cpp screenshot Settings without wiring up a simulated
    // touch sequence through the center tile. Real touch is unaffected —
    // this just calls the same private showSettings() centerTileClicked
    // Handler() does once paired.
    void debugEnterSettingsForSim() { showSettings(); }
    // Nexus 7570e7e5: lets the sim screenshot a card's Detail page.
    void debugShowDetailForSim(int cardIndex) { showDetailFor(cardIndex); }
    // Nexus 02dd5670: Settings is now a tabview (Display/Network/Device/
    // Updates) instead of one scrolling list, so there's no scroll offset
    // left to drive from sim_main.cpp — just the active tab index.
    // settingsContainer is the tabview itself once buildSettings() has run.
    void debugSetSettingsTabForSim(uint32_t tabIndex) {
        if (settingsContainer) lv_tabview_set_active(settingsContainer, tabIndex, LV_ANIM_OFF);
    }
    // Same idea, for the connection-detail popup (Nexus ad98fbf6: it now
    // carries the same Check-for-update/Update-now row Settings does) -
    // needs Grid built first since showConnDetail() overlays it.
    void debugEnterConnDetailForSim() { showGrid(); showConnDetail(); }
    // Same idea, for the Sleep & Display screen (Nexus 5532d64a) reached
    // from Settings' DISPLAY section.
    void debugEnterSleepSettingsForSim() { showSleepSettings(); }
    // Nexus 474052c6: lets sim_main.cpp screenshot the Pairing screen (the
    // "setup" mockup state) without a simulated tap on the center tile.
    void debugEnterPairingForSim() { showPairing(); }
    // Nexus 3844dcbc: Home screen picker (Settings > Display > Home screen > Change).
    void debugEnterHomePickerForSim() { showHomePicker(); }
#endif

private:
    enum class Mode { Grid, Detail, Pairing, Settings, Sleep, HomePicker };

    // Nexus 474052c6: 3x3 grid, center cell reserved for the clock +
    // pairing/connection status (buildCenterTile()) — 8 card tiles per page,
    // not 9. CENTER_CELL (CardApp.cpp) is the 0-based index of that cell
    // within the 9-cell grid; buildTile()/buildPlaceholderTile() map a
    // 0..7 "user slot" to the right grid cell, skipping it.
    static constexpr size_t TILES_PER_PAGE = 8; // 3 columns x 3 rows, minus the center
    static constexpr uint32_t FEEDBACK_MS = 1500;    // how long a button tile shows success/fail
    // Nexus 7175f3fc item 1: there is no automatic forward page rotation
    // any more (Kevin: "it seems to be auto scrolling to additional
    // screen") — page 1 is home, swipe/encoder changes pages, and after
    // this long with no touch the grid snaps back to page 1 on its own.
    // A host-configurable opt-in auto-rotate is explicitly future work.
    static constexpr uint32_t RETURN_TO_HOME_MS = 30000;
    static constexpr uint32_t PAIR_SUCCESS_MS = 2000; // how long the post-pair checkmark shows before returning to Grid

    struct Tile {
        CardApp* owner = nullptr;
        int cardIndex = -1; // CardStore slot; -1 for an empty placeholder tile
        char id[CardStore::Card::ID_LEN] = "";
        lv_obj_t* container = nullptr;
        lv_obj_t* iconObj = nullptr;  // CardIcons::create()'s box, reused in place for feedback
        CardStore::CardIcon icon = CardStore::CardIcon::None;
        CardStore::CardType type = CardStore::CardType::Info;
        uint32_t feedbackUntilMs = 0; // >0 while a button tile's success/fail border/icon override is showing
        // Nexus de310768: true from the moment a tap is handed to
        // ActionWorker until its result shows up via applyActionResult() —
        // separate from feedbackUntilMs, which only covers the AFTER state.
        // pendingSinceMs is a safety net only (the worker's own timeouts
        // mean a result always arrives within a few seconds); it clears a
        // stuck pending tile rather than leaving it looking pressed forever
        // if a result ever gets lost (e.g. this tile's slot got reused by a
        // CardStore version bump before the result arrived).
        bool pending = false;
        uint32_t pendingSinceMs = 0;
    };
    static constexpr uint32_t PENDING_TIMEOUT_MS = 5000;

    // Grid
    void showGrid();
    void buildGrid();
    void buildPairButton(lv_obj_t* headerBar);
    void buildHeaderClock(lv_obj_t* headerBar);
    void buildConnectionIndicator(lv_obj_t* headerBar);
    void buildUpdateBadge(lv_obj_t* headerBar); // Nexus ad98fbf6: small "Update vX" header hint
    void refreshHeaderStyles();
    void showConnDetail();
    void hideConnDetail();
    void buildTile(lv_obj_t* gridArea, int slot, int cardIndex, const CardStore::Card& card);
    void buildPlaceholderTile(lv_obj_t* gridArea, int slot);
    void buildCenterTile(lv_obj_t* gridArea, int col, int row); // clock + pairing/connection status
    void buildDots(lv_obj_t* parent, size_t pageCount, size_t page);
    void refreshGridStyles();
    void goToPage(int page); // clamps to [0, pageCount), rebuilds
    void onTileTapped(Tile& tile);
    void runButtonAction(Tile& tile, const CardStore::Card& card);
    void applyActionResult(const ActionWorker::Result& result); // Nexus de310768
    void noteActivity(); // bumps lastActivityMs — any touch while in Grid mode
    bool isPaired() const; // AuthToken::everPaired(), via ConnectionStatus

    // Detail
    void showDetailFor(int cardIndex);
    void buildDetail(const CardStore::Card& card);
    void refreshDetailStyles();
    void stepDetail(int direction); // cycle to next/prev card, used by swipe + encoder

    // Pairing
    void showPairing();
    void buildPairing();
    void refreshPairingStyles();
    void showNewCodeConfirm();
    void hideNewCodeConfirm();

    // Settings (Nexus b72414ab)
    void showSettings();
    void buildSettings();
    // Label left / value right on one line (Nexus 02dd5670): the tabbed
    // Settings screen's "no scrolling" requirement means every tab has to
    // fit its rows into ~150px, so the identity/connection facts use this
    // instead of a stacked two-line layout.
    void buildSettingsCompactRow(lv_obj_t* parent, const char* label, const char* value, lv_event_cb_t handler = nullptr);
    // handler == nullptr renders an inert "coming soon" row instead of a
    // tappable button — see buildSettings()'s not-landed-yet rows.
    void buildSettingsButtonRow(lv_obj_t* section, const char* label, lv_event_cb_t handler);
    // Heading + LCD_CELL card, used by the Sleep & Display screen (Nexus
    // 5532d64a) — that screen isn't squeezed into a ~150px tab, so it
    // keeps the pre-tabs section layout instead of buildSettingsCompactRow.
    lv_obj_t* buildSettingsSection(lv_obj_t* parent, const char* title);

    // Device rename (Nexus 4c522109 section B) — lv_textarea + lv_keyboard,
    // same on-device text-entry pattern already proven in QA/NameBadge.cpp.
    void showRenameOverlay();
    void hideRenameOverlay();
    static void renameClickedHandler(lv_event_t* e);
    static void renameSaveHandler(lv_event_t* e);
    static void renameCancelHandler(lv_event_t* e);

    // Generic Yes/No confirm overlay (Nexus 4c522109) — same chrome as
    // showNewCodeConfirm()'s pairing-code confirm, parameterized so both
    // "Set up Wi-Fi again" and "Factory reset" can reuse it instead of each
    // hand-rolling their own modal.
    void showConfirmOverlay(const char* message, const char* confirmLabel, lv_color_t confirmColor, lv_event_cb_t yesHandler);
    void hideConfirmOverlay();
    static void confirmOverlayCancelHandler(lv_event_t* e);

    // Wi-Fi re-setup (Nexus 4c522109 section A2) and factory reset
    // (section C) — both confirm-gated via showConfirmOverlay() above.
    static void wifiResetupClickedHandler(lv_event_t* e);
    static void wifiResetupConfirmedHandler(lv_event_t* e);
    static void desktopGoBackClickedHandler(lv_event_t* e);
    static void desktopGoBackConfirmedHandler(lv_event_t* e);
    static void factoryResetClickedHandler(lv_event_t* e);
    static void factoryResetConfirmedHandler(lv_event_t* e);

    // Check-for-update / Update-now control (Nexus ad98fbf6), shared
    // between Settings' DEVICE section and the header connection-detail
    // overlay (Jared: "same button in Settings and the header detail").
    // Only one of those two hosts is ever on screen at a time, so
    // updateRow* below always points at whichever one most recently built
    // it; paintUpdateRow() repaints that instance from OtaWorker's state.
    void buildUpdateRow(lv_obj_t* parent);
    void paintUpdateRow();

    // Sleep & brightness (Nexus 5532d64a). Reached from Settings' DISPLAY
    // section (both the Brightness and Sleep timeout rows open the same
    // screen, same pattern as buildUpdateRow() sharing one implementation
    // between two hosts) — back returns to Settings, never Grid.
    void showSleepSettings();
    void buildSleepSettings();
    void refreshSleepSettingsStyles(); // keeps the widgets honest if SleepManager's state changed elsewhere (e.g. the /sleep-config HTTP route) while this screen is open
    static void sleepBackClickedHandler(lv_event_t* e);
    static void sleepModeChangedHandler(lv_event_t* e); // Nexus 5dfe58df: Always on / Timeout / Schedule picker
    static void sleepBrightnessChangedHandler(lv_event_t* e); // LV_EVENT_VALUE_CHANGED: live preview
    static void sleepBrightnessReleasedHandler(lv_event_t* e); // LV_EVENT_RELEASED: persist to NVS
    static void sleepTimeoutChangedHandler(lv_event_t* e);
    static void sleepNightChangedHandler(lv_event_t* e); // shared by both hour dropdowns

    static void tileClickedHandler(lv_event_t* e);
    static void centerTileClickedHandler(lv_event_t* e); // Pairing (unpaired) or Settings (paired)
    static void gridGestureHandler(lv_event_t* e);
    static void gridTouchStartHandler(lv_event_t* e); // LV_EVENT_PRESSED: resets gestureSuppressesTap
    static void pagerStripClickedHandler(lv_event_t* e);
    static void detailGestureHandler(lv_event_t* e);
    static void backClickedHandler(lv_event_t* e);
    static void actionClickedHandler(lv_event_t* e);
    static void connIndicatorClickedHandler(lv_event_t* e);
    static void connDetailDismissHandler(lv_event_t* e);
    static void pairingBackClickedHandler(lv_event_t* e);
    static void newCodeClickedHandler(lv_event_t* e);
    static void confirmNewCodeYesHandler(lv_event_t* e);
    static void confirmNewCodeNoHandler(lv_event_t* e);
    static void settingsBackClickedHandler(lv_event_t* e);
    static void settingsRepairClickedHandler(lv_event_t* e);
    static void settingsSleepClickedHandler(lv_event_t* e); // opens showSleepSettings()
    // Nexus 3844dcbc: Settings > Display > Home screen (TV Room remote / Classic tiles).
    void showHomePicker();
    void buildHomeScreenRow(lv_obj_t* parent);
    static void settingsHomeChangeClickedHandler(lv_event_t* e);
    static void homePickerChosen(RoomRemoteCore::HomeScreen choice, void* user);
    static void homePickerBack(void* user);
    HomeScreenPickerView homePicker;
    static void updateRowClickedHandler(lv_event_t* e);

    lv_obj_t* root = nullptr; // parent given by AppManager; persists across Grid/Detail/Pairing

    Mode mode = Mode::Grid;

    // Grid-mode state
    lv_obj_t* gridContainer = nullptr; // the single child of root while in Grid mode (header+grid+dots)
    Tile tiles[TILES_PER_PAGE];
    uint32_t lastSeenVersion = 0xFFFFFFFF; // force a rebuild on first onEnter/onTick
    int currentPage = 0;
    // Any touch while in Grid mode (swipe, tile tap, dot) bumps this; once
    // it's been this long with nobody touching the badge, onTick() snaps
    // back to page 1 on its own (Nexus 7175f3fc item 1).
    uint32_t lastActivityMs = 0;
    // Nexus b72414ab item 3: a swipe that starts on a tile must not also
    // read as a tap on that tile. gridGestureHandler() sets this the
    // instant a gesture resolves (always strictly before the matching
    // LV_EVENT_CLICKED/RELEASED, since a gesture only fires while the
    // finger is still down); onTileTapped() checks-and-clears it instead
    // of running the tap. gridTouchStartHandler() (LV_EVENT_PRESSED, wired
    // on gridArea and every tile) clears it at the start of each new touch
    // so a later, unrelated tap is never suppressed by a stale flag.
    bool gestureSuppressesTap = false;

    // Nexus 83151cc1 (ghost taps / phantom HA toggles - the bookshelf light
    // turning itself on and off): the gate onTileTapped() runs before
    // trusting a tile's CLICKED event enough to fire its action. Set by
    // gridTouchStartHandler() (LV_EVENT_PRESSED) at the start of every new
    // touch, same as gestureSuppressesTap above - see classifyTouchForGate()
    // in CardApp.cpp for what they're checked against.
    lv_point_t pressStartPoint{-1, -1};
    uint32_t pressStartMs = 0;
    uint32_t lastAcceptedTapMs = 0; // debounce anchor; 0 = no accepted tap yet this boot

    // Center-tile widgets (Nexus 7175f3fc items 4+5, moved from the header
    // into the grid's center cell by 474052c6) — held directly rather than
    // rebuilt every tick the way the tile grid itself is, since the clock
    // and connection indicator change far more often than CardStore's
    // version (every second, vs. only when the host pushes).
    lv_obj_t* timeLabel = nullptr;
    lv_obj_t* connDot = nullptr;
    lv_obj_t* connWordLabel = nullptr;
    lv_obj_t* connDetailOverlay = nullptr; // non-null only while the tapped detail popup is up
    lv_obj_t* updateBadgeLabel = nullptr; // Nexus ad98fbf6: "Update vX" hint, blank text when up to date

    // Detail-mode widgets
    int detailIndex = -1;
    // Nexus ae06dfe9 (Codex PR #16/#22 P1s): detailIndex alone goes stale
    // the moment CardStore evicts or compacts around it — a different card
    // can end up at that slot while Detail mode keeps showing the old
    // title/value and sends actions against the new occupant. onTick()
    // re-resolves detailIndex from this stable id whenever version()
    // changes, closing back to Grid if the id no longer exists.
    char detailCardId[CardStore::Card::ID_LEN] = "";
    lv_obj_t* detailContainer = nullptr;
    lv_obj_t* detailHeaderBar = nullptr;
    lv_obj_t* detailTitle = nullptr;
    lv_obj_t* detailValue = nullptr;
    lv_obj_t* detailSubtitle = nullptr;
    lv_obj_t* detailAge = nullptr;
    lv_obj_t* detailPos = nullptr;
    lv_obj_t* detailChart = nullptr;
    lv_chart_series_t* detailChartSeries = nullptr;
    // Only built for a CardStore::CardType::Button card viewed in Detail
    // (reachable only by encoder-cycling onto one) — see ActionClient.h.
    lv_obj_t* detailActionBtn = nullptr;
    lv_obj_t* detailActionStatus = nullptr;
    // Nexus de310768: non-empty cardId while Detail's "Tap to run" button is
    // waiting on ActionWorker's result; applyActionResult() matches against
    // this the same way it matches grid tiles against Tile::id.
    char detailActionPendingCardId[CardStore::Card::ID_LEN] = "";
    uint32_t detailActionPendingSinceMs = 0; // safety-net timeout, same reasoning as Tile::pendingSinceMs

    // Pairing-mode widgets
    lv_obj_t* pairingContainer = nullptr;
    lv_obj_t* pairCodeLabel = nullptr;
    lv_obj_t* pairStatusLabel = nullptr;
    lv_obj_t* confirmOverlay = nullptr; // non-null only while "New pairing code?" is up
    // Nexus 365ba2c6: a successful pair used to leave the *same* "this code
    // is no longer active" wording a plain timeout shows — Kevin read that
    // as an error. true from the tick AuthToken::pairCodeConsumed() first
    // reports the code as used, until PAIR_SUCCESS_MS later auto-returns to
    // Grid.
    bool pairSuccessShown = false;
    uint32_t pairSuccessAtMs = 0;
    // True when Pairing was reached via Settings' "Re-pair" row rather
    // than the first-run "Pair" button — back (and the post-pair
    // auto-return) should land wherever the user actually came from.
    bool pairingReturnsToSettings = false;

    // Settings-mode widgets. Nexus 02dd5670: settingsContainer is now the
    // lv_tabview itself (Display/Network/Device/Updates), not a scrolling
    // list container — debugSetSettingsTabForSim() above drives it directly.
    lv_obj_t* settingsContainer = nullptr;

    // Sleep-mode widgets (Nexus 5532d64a, mode picker added in 5dfe58df)
    lv_obj_t* sleepContainer = nullptr;
    lv_obj_t* sleepModeDropdown = nullptr;
    lv_obj_t* sleepBrightnessSlider = nullptr;
    lv_obj_t* sleepBrightnessValueLabel = nullptr;
    lv_obj_t* sleepTimeoutSection = nullptr;
    lv_obj_t* sleepTimeoutDropdown = nullptr;
    lv_obj_t* sleepNightSection = nullptr;
    lv_obj_t* sleepNightStartDropdown = nullptr;
    lv_obj_t* sleepNightEndDropdown = nullptr;

    // Rename overlay (Nexus 4c522109) — non-null only while it's up.
    lv_obj_t* renameOverlay = nullptr;
    lv_obj_t* renameTextarea = nullptr;

    // Check-for-update / Update-now row (Nexus ad98fbf6) - built fresh by
    // buildUpdateRow() inside whichever of Settings/header-detail is
    // currently on screen; see that function's doc comment above.
    lv_obj_t* updateRowLabel = nullptr;
    lv_obj_t* updateRowBtn = nullptr;
    lv_obj_t* updateRowBtnLabel = nullptr;
};
