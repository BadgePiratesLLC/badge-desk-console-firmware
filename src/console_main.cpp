// Desk console entry point — Nexus 7ea89cbf (Badge desk console P1).
//
// Separate from src/main.cpp on purpose: main.cpp is the QA self-test
// firmware this repo already ships, and the desk console is a different
// product built from the same hardware abstraction layer (lib/BadgeHAL).
// Selected by the `desk_console` PlatformIO environment (see
// platformio.ini's build_src_filter), never both at once.
//
// UNTESTED ON HARDWARE: gated on Kevin's CC13 display bring-up (Nexus
// 2977d950). Everything below compiles against the same HAL used by the
// verified QA firmware, but no desk-console build has been flashed to a
// CC13 or CC15 board yet. Do not represent this as running until that
// happens.
#include <Arduino.h>
#include <lvgl.h>
#include <Wire.h>
#include <esp_log.h>
#include "board_config.h"
#include "pins.h"
#include "Hardware/Screen_Module.h"
#include "Hardware/RotaryEncoder_Module.h"
#include "Hardware/WiFi_Module.h"
#include "Hardware/BadgeVersion.h"
#include "Hardware/ResetLog.h"
#include "Console/BootSplash.h"
#include "Console/WiFiProvisioning.h"
#include "Console/AppManager.h"
#include "Console/UsageServer.h"
#include "Console/AgentStatusServer.h"
#include "Console/AuthToken.h"
#include "Console/CardStore.h"
#include "Console/DeviceName.h"
#include "Console/Mdns.h"
#include "Console/WiFiChangeManager.h"
#include "Console/ConsoleClock.h"
#include "Console/HomeAssistantClient.h"
#include "Console/FeedClient.h"
#include "Console/ActionWorker.h"
#include "Console/RoomRemoteLink.h"
#include "Console/TouchLog.h"
#include "QA/ota.hpp"
#include "Console/OtaWorker.h"
#include "Console/SleepManager.h"
#include <ESPmDNS.h>
#include "Console/NetWatchdog.h"

#define CONSOLE_HOR_RES 240
#define CONSOLE_VER_RES 320
#define CONSOLE_ROTATION LV_DISPLAY_ROTATION_270
#define CONSOLE_DRAW_BUF_SIZE (CONSOLE_HOR_RES * CONSOLE_VER_RES / 10 * (LV_COLOR_DEPTH / 16))

static uint32_t consoleDrawBuf[CONSOLE_DRAW_BUF_SIZE / 4];

static uint32_t console_tick(void) { return millis(); }

// Reads the same EFUSE_BLOCK1 psram_cap bits setup()'s [hwid] line reads
// (see the comment there) and, when they say this die was never fused with
// PSRAM, mutes the IDF "psram" log tag before IDF's own PSRAM init runs.
// That init happens as an ESP_SYSTEM_INIT_FN step inside start_cpu0_default(),
// which runs *after* global C++ constructors (this function) fire via
// __libc_init_array() — so this is the latest point in the boot sequence
// still guaranteed to land before the "E (xxx) psram: PSRAM ID read error"
// line IDF emits on these no-PSRAM-die N16 boards. Nexus 4394e59f settled
// that this error is expected/benign on confirmed no-PSRAM-die hardware; it
// is NOT silenced on boards whose efuse says PSRAM should be present (that
// MISMATCH case is the genuine HW-fault signature and must stay loud).
__attribute__((constructor))
static void console_mute_benign_psram_log() {
    constexpr uint32_t EFUSE_BLOCK1_ADDR = 0x60007044u;
    auto blk1Word = [](int n) -> uint32_t {
        return *reinterpret_cast<volatile uint32_t*>(EFUSE_BLOCK1_ADDR + 4 * n);
    };
    uint32_t psramCapLo = (blk1Word(4) >> 3) & 0x03;
    uint32_t psramCapHi = (blk1Word(5) >> 19) & 0x01;
    uint32_t psramCap = (psramCapHi << 2) | psramCapLo;
    if (psramCap == 0) {
        esp_log_level_set("psram", ESP_LOG_NONE);
    }
}

// Boot splash — Nexus f43f153a, redrawn as real ASCII/ANSI art for Nexus
// b6278d97 (Kevin on the f43f153a splash: "I wanted it to look like ascii
// art.. not quite there yet"; round 2: "2!! .. that is it.. perfect ..
// lets go with 2" — the DOS-style figlet "BP LABS" design). Raw TFT_eSPI
// draws, same technique src/QA/ota.cpp's indicate_*() screens already use,
// so this paints through the shared `tft` instance (Hardware/Screen_Module.h)
// during setup(), before LVGL's own flush loop (loop()'s lv_timer_handler())
// ever runs. Before this, setup() drew nothing until AppManager::init()'s
// LVGL tree got its first flush — Wi-Fi connect plus the OTA check, several
// seconds — during which the panel showed raw post-reset GRAM content,
// which reads as a plain white screen.
//
// The actual drawing lives in include/Console/BootSplash.h (ported from
// QACode_27, Nexus 10f4e073 — this repo's own splash, pre-port, was the
// older f43f153a block-glyph design and never got Kevin's b6278d97
// revision; porting it here keeps the boot screen identical to what's
// live today instead of regressing to a design Kevin already replaced).
//
// bootSplashLogTick() is the typewriter-reveal piece: the status line types
// out each real boot step as it happens, with zero added boot time, which
// only works if the reveal gets to advance WHILE a slow step is still
// blocking setup(). WiFiProvisioning.cpp's tryConnect() retry loop calls it
// on every 250ms tick for exactly this reason — never add a new delay()
// anywhere to do this.
namespace {

void bootSplashDraw() {
    BootSplash::draw(tft, "Badge Desk Console", BADGE_VERSION);
}

void bootSplashLogStart(const char* text, BootSplash::Log::Level level = BootSplash::Log::Level::Info) {
    BootSplash::Log::start(millis(), text, level);
    BootSplash::Log::render(tft, millis());
}

void bootSplashLogResult(const char* suffix, BootSplash::Log::Level level = BootSplash::Log::Level::Info) {
    BootSplash::Log::appendResult(suffix, level);
    BootSplash::Log::render(tft, millis());
}

} // namespace

// Exposed (not static) so WiFiProvisioning.cpp can call it from inside its
// own blocking retry loop without a new header dependency on all of
// BootSplash.h — see the comment above.
void bootSplashLogTick() {
    BootSplash::Log::render(tft, millis());
}

// Nexus 5532d64a: true for the remainder of a physical touch that started
// while the badge was asleep (dimmed or fully off). That first tap's whole
// press-to-release cycle is reported to LVGL as RELEASED — never PRESSED —
// so no tile, button, or gesture handler anywhere ever sees it. It exists
// only to wake the screen; a second, later tap behaves completely normally.
static bool consoleSwallowingWakeTap = false;

static void console_touchpad_read(lv_indev_t* indev, lv_indev_data_t* data) {
    uint16_t x, y;
    if (Screen_Module_GetTouch(x, y)) {
        if (consoleSwallowingWakeTap) {
            data->state = LV_INDEV_STATE_RELEASED;
            return;
        }
        bool wasAsleep = SleepManager::isAsleep();
        SleepManager::noteActivity();
        if (wasAsleep) {
            consoleSwallowingWakeTap = true;
            data->state = LV_INDEV_STATE_RELEASED;
            return;
        }
        data->state = LV_INDEV_STATE_PRESSED;
        data->point.x = x;
        data->point.y = y;
        lv_point_t p{ (lv_coord_t)x, (lv_coord_t)y };
        AppManager::routeTouch(p);
    } else {
        consoleSwallowingWakeTap = false;
        data->state = LV_INDEV_STATE_RELEASED;
    }
}

void setup() {
    Serial.begin(115200);

    // Nexus 453b2f9b round 2: before anything else gets a chance to call
    // ESP.restart() (Wi-Fi re-provisioning, OTA, NetWatchdog), so there's
    // never a boot-time window where a restart would go unrecorded.
    ResetLog::begin();

    // Hold the backlight off across panel init (Nexus f43f153a). TFT_eSPI's
    // init(), called from lv_tft_espi_create() below, turns the backlight on
    // as its LAST step, once the panel has already been reset and reloaded
    // with driver init commands — whatever random content survived that
    // reset in GRAM is what gets lit up. Forcing TFT_BL back off right after
    // that call returns, painting the splash, and only then turning it back
    // on keeps the user from ever seeing that raw GRAM flash.
    pinMode(TFT_BL, OUTPUT);
    digitalWrite(TFT_BL, LOW);

    // Record the chip's real PSRAM size on every boot. Nexus 71d79183 saw an
    // "E (276) psram: PSRAM ID read error" on a boot ROM line *before* this
    // code runs, immediately after a software reset (RTC_SW_CPU_RST) from the
    // OTA boot-loop bug fixed below. boards/bp_cc15_n16r2.json already
    // declares this part as quad PSRAM (memory_type qio_qspi, BOARD_HAS_PSRAM)
    // and CHANGELOG.md documents that config working on this same board
    // family elsewhere. Nexus 4394e59f: a clean single POWERON boot still
    // reads 0 bytes, which rules out the reset-timing theory above — the ID
    // read error is reproducible cold, not just after a fast software reset.
    Serial.printf("[boot] PSRAM size: %u bytes\n", (unsigned)ESP.getPsramSize());

    // Nexus 4394e59f: disambiguate "wrong module fitted" (die never had
    // PSRAM) from "hardware fault" (die has PSRAM, something on the board
    // keeps it from answering) using the flash/PSRAM capability bits burned
    // into EFUSE_BLOCK1 at manufacture — independent of external solder/
    // traces, and readable over a normal boot, no BOOT-strap needed. Read as
    // raw registers (not the esp_efuse_table.h field API) because this
    // project's pinned arduino-esp32 core (2.0.11 / esp-idf ~4.4) doesn't
    // declare ESP_EFUSE_PSRAM_CAP/FLASH_CAP by name; the bit offsets below
    // are copied from esptool's esp32s3 target (get_psram_cap/get_flash_cap),
    // which reads this same silicon directly, so they're IDF-version-proof.
    {
        constexpr uint32_t EFUSE_BLOCK1_ADDR = 0x60007044u;
        auto blk1Word = [](int n) -> uint32_t {
            return *reinterpret_cast<volatile uint32_t*>(EFUSE_BLOCK1_ADDR + 4 * n);
        };
        uint32_t flashCap = (blk1Word(3) >> 27) & 0x07;
        uint32_t psramCapLo = (blk1Word(4) >> 3) & 0x03;
        uint32_t psramCapHi = (blk1Word(5) >> 19) & 0x01;
        uint32_t psramCap = (psramCapHi << 2) | psramCapLo;
        const char* psramDesc = psramCap == 0 ? "None" : psramCap == 1 ? "8MB" :
            psramCap == 2 ? "2MB" : psramCap == 3 ? "16MB" : psramCap == 4 ? "4MB" : "Unknown";
        Serial.printf("[hwid] efuse psram_cap=%u(%s) flash_cap=%u psram_detected=%u -> %s\n",
            psramCap, psramDesc, flashCap, (unsigned)ESP.getPsramSize(),
            (psramCap != 0 && ESP.getPsramSize() == 0) ? "MISMATCH (die has PSRAM, not detected -> HW fault)" :
            (psramCap == 0) ? "NO PSRAM DIE (wrong module fitted)" : "MATCH");
    }

    lv_init();
    lv_tick_set_cb(console_tick);

    lv_display_t* disp = lv_tft_espi_create(CONSOLE_HOR_RES, CONSOLE_VER_RES, consoleDrawBuf, sizeof(consoleDrawBuf));
    lv_display_set_rotation(disp, CONSOLE_ROTATION);

    // lv_tft_espi_create() above only rotates ITS OWN private TFT_eSPI
    // instance (see lv_tft_espi.cpp's resolution_changed_event_cb) - it never
    // touches the shared `tft` from Screen_Module.h that OTA's raw-draw
    // indicate_*() functions use directly. src/main.cpp (the QA firmware)
    // already calls this for exactly that reason; this entry point copied
    // the two lines above but dropped this one, which left the global `tft`
    // thinking the panel was still portrait 240x320 instead of the real
    // landscape 320x240 - the shared tft.fillScreen() calls in ota.cpp only
    // painted the left 240 of a physically 320-wide panel, leaving the
    // right strip showing whatever garbage was already in GRAM. Nexus
    // 08cd37a2.
    setScreenRotation(CONSOLE_ROTATION);

    // lv_tft_espi_create() above already turned the backlight back on
    // (TFT_eSPI::begin()'s last step) — force it off one more beat, paint
    // the splash through the shared `tft`, then light it. The gap this
    // closes is now just these few instructions, not the several seconds
    // of Wi-Fi connect + OTA check that used to run with nothing drawn.
    digitalWrite(TFT_BL, LOW);
    bootSplashDraw();
    // The display is the thing that just finished drawing the line below —
    // "ok" here isn't canned, it's simply true by the time this call runs.
    bootSplashLogStart("> display ...");
    bootSplashLogResult(" ok");
    digitalWrite(TFT_BL, HIGH);

    Wire.begin(TOUCH_I2C_SDA, TOUCH_I2C_SCL);
    Screen_Module_InitTouch();

    Wire.beginTransmission(0x38);
    bool touchPresent = (Wire.endTransmission() == 0);
    if (touchPresent) {
        lv_indev_t* indev = lv_indev_create();
        lv_indev_set_type(indev, LV_INDEV_TYPE_POINTER);
        lv_indev_set_read_cb(indev, console_touchpad_read);
        // Nexus b72414ab item 3: LVGL's default gesture threshold (50px,
        // LV_INDEV_DEF_GESTURE_LIMIT) is a lot of travel to demand from a
        // resistive/capacitive panel this small before a swipe even
        // registers — Kevin's "I can not easily get to the second page"
        // was this as much as anything. 24px still comfortably clears an
        // accidental finger wobble on a tap.
        lv_indev_set_gesture_min_distance(indev, 24);
    }

#if HAS_ROTARY_ENCODER
    RotaryEncoder_Module_Init();
#endif

    // Shared HTTP auth token + last-known cards: both need to exist
    // before Wi-Fi provisioning's portal page (which shows the token) and
    // the HTTP server (which enforces it) come up.
    AuthToken::begin();
    CardStore::begin();

    // Nexus 4c522109: device name needs to exist before Mdns::begin() below
    // reads it (and before Settings/GET-/device show it).
    DeviceName::begin();

    // Wi-Fi provisioning: buyer-doable, no serial console and no
    // hardcoded/pre-loaded SSID (Nexus 71d79183 AC4). A previously
    // provisioned unit reconnects on its own; a fresh unit opens a
    // captive portal any phone will surface automatically. The same
    // portal page also displays the /cards + /usage auth token (Nexus
    // 7c9c1a15) so whoever provisions the badge can copy it into the
    // host-side pusher config.
    // Nexus b6e31c9b round 3: tagged because this is the one setup() stretch
    // (until NetWatchdog::begin() below arms a task watchdog on this task)
    // where nothing feeds any watchdog at all, and WiFiProvisioning::begin()
    // can block here for up to kBootConnectAttempts * kStationConnectTimeoutMs
    // (2*15s today) in tryConnect()'s delay loop if the saved network is slow
    // to answer — the leading suspect for the live "panic-wdt (uptime 0s,
    // heap 0/0 free/min)" entry this round's instrumentation exists to pin
    // down next time it happens.
    ResetLog::markBootPhase("boot:wifi");
    bootSplashLogStart("> wifi ...");
    WiFiProvisioning::begin();
    // begin() only ever returns once station mode is actually connected
    // (see its header comment), so getConnectedWiFiSSID()/getWiFiIPAddress()
    // are safe to read here — Nexus b6278d97's typed-log add-on.
    {
        char wifiResult[56]; // SSID can be up to 32 chars + " " + a dotted IPv4 + margin
        snprintf(wifiResult, sizeof(wifiResult), " %s %s", getConnectedWiFiSSID().c_str(),
                  getWiFiIPAddress().c_str());
        bootSplashLogResult(wifiResult);
    }

    // Nexus 453b2f9b (RELEASE BLOCKER): must come right after the first
    // successful connect — begin() arms the task watchdog on THIS task
    // (the one that's about to become loop()'s task) and the Wi-Fi
    // disconnect/reconnect handler, so there is no boot-time window where
    // a disassociation or a wedge would go unanswered.
    ResetLog::markBootPhase("boot:netwd");
    NetWatchdog::begin();

    // Header clock (Nexus 7175f3fc item 4). Non-blocking — just schedules
    // SNTP; CardApp shows "--:--" until it actually lands.
    ConsoleClock::begin();

    // OTA re-proof (Nexus 71d79183 AC5). The QA badge firmware only ever
    // calls OTA::checkOTASync() from a menu item (src/QA/Menu.cpp) — there is
    // no automatic boot-time check anywhere in this codebase. The desk
    // console has no settings menu yet, so until one exists this is the
    // equivalent trigger: check once per boot, after Wi-Fi is up. It
    // publishes/consumes under BADGE_CODE_NAME, which is DESK-N16R2 for this
    // env (see Hardware/BadgeVersion.h) — never QA-N16R2.
    //
    // checkOTASync() (unchanged, still used by the QA menu) is NOT safe to
    // call unconditionally here: every one of its exit paths either restarts
    // the device or hangs forever, which on real hardware (no DESK-N16R2
    // manifest published yet) was an infinite boot loop the instant setup()
    // reached this line - caught by Jared on 2026-11-23. checkOTABootSafe()
    // only restarts after an update actually flashes successfully; every
    // other outcome (unreachable server, no manifest, already latest, failed
    // download) logs and falls through so the app still boots. It also has
    // its own independent boot-loop guard in case something else goes wrong.
    ResetLog::markBootPhase("boot:ota");
    bootSplashLogStart("> ota check ...");
    OTA::checkOTABootSafe();
    {
        char otaResult[48];
        snprintf(otaResult, sizeof(otaResult), " %s", OTA::otaStatusLine().c_str());
        bootSplashLogResult(otaResult);
    }

    UsageServer::begin(80);
    AgentStatusServer::begin();

    // Nexus 83151cc1: token-gated GET /touch-log, same shared listener -
    // must come after UsageServer::begin() the same way OtaWorker/
    // ActionWorker's own routes do below.
    TouchLog::begin();

    // mDNS (Nexus 281ee5a2 / 06dd5936 item 3, hostname-from-device-name and
    // the "badgeconsole" service type added by Nexus 4c522109): lets
    // someone on the same Wi-Fi reach GET /layout, or badge-console-host
    // rediscover this badge after a Wi-Fi change, as
    // "http://desk-console-<name>.local/" instead of hunting for the
    // DHCP-assigned IP. Derived from DeviceName (unique per device once a
    // buyer names it; MAC-suffixed by default) so two desk consoles on the
    // same LAN never collide on one mDNS name. Best-effort: a false return
    // just means no .local name this boot — the plain IP (shown on the
    // badge's own screen) still works, so this is never worth blocking or
    // rebooting over.
    bootSplashLogStart("> mdns ...");
    {
        bool mdnsOk = Mdns::begin();
        bootSplashLogResult(mdnsOk ? " ok" : " FAIL", mdnsOk ? BootSplash::Log::Level::Info : BootSplash::Log::Level::Fail);
    }

    // HA direct (Nexus 06dd5936 STEP 2 item 1). Registers POST /ha-config
    // on UsageServer's shared listener and, if a host/token are already
    // persisted from a prior boot, starts the WebSocket connect/backoff
    // state machine. A no-op (configured() stays false) until something
    // POSTs /ha-config — there is no on-badge config page yet (item 3).
    HomeAssistantClient::begin();
    RoomRemoteLink::begin(); // Nexus 3844dcbc: TV Room remote entities (after the HA client, before ActionWorker starts its task)

    // Keyless feeds direct from the badge (Nexus 06dd5936 STEP 2 item 2,
    // Jared's 14:59 ruling, build order position 2 — weather/stocks/sports
    // over public HTTPS, setInsecure(), one TLS session at a time). Same
    // "interim POST /*-config until item 3's page exists" pattern as
    // HomeAssistantClient::begin() above, registered on the same shared
    // listener. A no-op until something POSTs /feed-config.
    FeedClient::begin();

    // Gap #4 (Nexus ad98fbf6): checkOTABootSafe() above only ever fires at
    // power-on, which is why every release this week needed Kevin to
    // unplug the console. OtaWorker now re-checks every 6h on its own task
    // (never the UI task — see its header comment), backs the Settings/
    // header-detail "Check for update" button, and registers the token-
    // gated GET /ota-status, POST /ota-check, POST /ota-update routes the
    // host's per-device "Update now" button calls remotely (Jared: "same
    // pattern as /cards"). Registered after UsageServer::begin() like
    // ActionWorker below, on the same shared listener.
    OtaWorker::begin();

    // Nexus de310768: every outbound call this module set makes (HA's REST
    // + WebSocket traffic, the host-mediated /action POST, and HA's
    // periodic re-snapshot) now runs on ActionWorker's own FreeRTOS task,
    // pinned off the UI's core — not loop() below, which used to call
    // HomeAssistantClient::loop() directly and block the whole badge for
    // however long an unreachable HA/host took to time out. Must come
    // after HomeAssistantClient::begin() (loads config, registers
    // /ha-config) and UsageServer::begin() (ActionWorker registers
    // GET /action-status on the same shared listener).
    ActionWorker::begin();

    // Nexus 06dd5936 STEP 2: Jared asked for a real free_heap/min_free_heap
    // baseline off the console before sizing the on-badge TLS feed work or
    // the HA WebSocket client. Printed here (post-WiFi/OTA, same point the
    // app settles into steady state) so it's visible over serial on the
    // bench without needing the HTTP page; GET / on this build reports the
    // same two numbers for anyone who only has network access.
    Serial.printf("[heap] free=%u min_free=%u psram_free=%u (0 psram_free is expected/benign on a no-PSRAM-die N16 board, see console_mute_benign_psram_log above)\n",
                  (unsigned)ESP.getFreeHeap(), (unsigned)ESP.getMinFreeHeap(), (unsigned)ESP.getFreePsram());

    // Nexus 5532d64a: takes over ownership of TFT_BL from this point on —
    // everything above (the f43f153a boot-flash guard, bootSplashDraw())
    // drove it with plain digitalWrite() because this module (and LVGL's
    // own first frame) didn't exist yet. Applies the persisted brightness,
    // which may be less than the full-on digitalWrite(TFT_BL, HIGH) above
    // just set.
    SleepManager::begin(TFT_BL);

    bootSplashLogStart("> ready");

    ResetLog::markBootPhase("boot:ui-init");
    lv_obj_t* root = lv_screen_active();
    AppManager::init(root);

    // Nexus b978dcc8: DRAW_MAIN_END on the screen root fires on every
    // actual repaint (a repaint always walks the full z-order stack under
    // whatever area got invalidated, root included) - this is the
    // cheapest hook that sees "something really reached the draw buffer"
    // without touching the bundled lv_tft_espi flush callback. See
    // TouchLog::noteFirstDrawIfPending()'s header comment.
    lv_obj_add_event_cb(root, [](lv_event_t*) { TouchLog::noteFirstDrawIfPending(); },
                         LV_EVENT_DRAW_MAIN_END, nullptr);
}

void loop() {
    // Nexus b6e31c9b round 3: first loop() iteration means setup() finished
    // clean — overwrites whatever "boot:*" checkpoint was last marked so a
    // panic from here on reads "phase loop", not a stale setup stage that
    // already finished fine.
    ResetLog::markBootPhase("loop");

    // Nexus 453b2f9b: feeds the task watchdog armed in setup() and drives
    // the Wi-Fi reconnect/backoff + gateway-reachability soft-reboot — see
    // NetWatchdog.h. Runs first and unconditionally, every iteration,
    // same reasoning as any watchdog feed: whatever else below does or
    // doesn't finish, this one must not be skipped.
    NetWatchdog::loop();
    // Nexus b6e31c9b: RTC-memory snapshot of heap/uptime "as of the last
    // time loop() was definitely still running" — cheap reads, no I/O.
    // If the next thing that happens is a panic/watchdog reset instead of
    // another loop() iteration, ResetLog::begin() on the next boot uses
    // this to record what the crash actually looked like, since the
    // crashed code itself never gets a chance to call ResetLog::record().
    ResetLog::noteAlive();

    // Nexus d2f116ae P2: OTA::installUpdate() draws straight to the raw
    // TFT from whichever task is running it (OtaWorker's unattended
    // install is on a different core than this loop). LVGL has no idea
    // that's happening, so letting lv_timer_handler()/AppManager::tick()
    // keep driving it here — e.g. because a tap woke the screen mid-
    // download — would repaint over the OTA progress screen and fight it
    // for the same display. Skip both entirely for as long as an install
    // (any caller — tap, /ota-update, or the night-window auto-install) is
    // actually flashing; touch detection briefly not being serviced for
    // that window is the same tradeoff a human-watched tap-to-update
    // already makes on this exact path.
    if (!OTA::installInProgress()) {
        lv_timer_handler();
        SleepManager::tick();
        // Nexus 5532d64a: once the backlight is fully off, nobody can see
        // the screen — skip AppManager::tick() (card refresh, animations,
        // the header clock) so there's nothing left running but touch
        // detection (still serviced by lv_timer_handler() above) and the
        // HTTP server below. Wi-Fi/HA/feed traffic lives on
        // ActionWorker's/HomeAssistantClient's own tasks, untouched by
        // this — CardStore keeps getting fresher the whole time the
        // screen is dark.
        if (!SleepManager::isBacklightOff()) {
            AppManager::tick();
        }
    }
    UsageServer::handleClient();
    WiFiChangeManager::tick(); // Nexus 4c522109 — non-blocking, see its own header comment
    // Nexus de310768: HomeAssistantClient::loop() no longer runs here — see
    // the ActionWorker::begin() comment in setup(). This loop is now pure
    // UI: LVGL ticks, app tick, and the local-origin HTTP server (bounded,
    // no outbound calls of its own).
    delay(5);
}
