#include "Console/SleepManager.h"
#include "Console/ConsoleClock.h"
#include "Console/UsageServer.h"
#include "Console/AuthToken.h"
#include "Hardware/Backlight_Module.h"
#include <Arduino.h>
#include <Preferences.h>
#include <ArduinoJson.h>

namespace SleepManager {

namespace {

constexpr const char* kNamespace = "sleep";
constexpr uint32_t kDimDurationMs = 30000; // "dim to about 20% for 30s" before full off
constexpr uint32_t kNightWakeMs = 60000;   // fallback wake window if idleTimeoutMin is 0

SleepScheduleCore::Settings cfg;
SleepScheduleCore::RuntimeState rt;
uint8_t brightnessPct = 100;

constexpr uint8_t kValidTimeouts[] = {0, 1, 5, 15, 30, 60};
constexpr size_t kValidTimeoutCount = sizeof(kValidTimeouts) / sizeof(kValidTimeouts[0]);

uint8_t snapToValidTimeout(uint8_t minutes) {
    uint8_t best = kValidTimeouts[0];
    int bestDiff = 1000;
    for (size_t i = 0; i < kValidTimeoutCount; i++) {
        int diff = (int)minutes - (int)kValidTimeouts[i];
        if (diff < 0) diff = -diff;
        if (diff < bestDiff) {
            bestDiff = diff;
            best = kValidTimeouts[i];
        }
    }
    return best;
}

void applyAction(SleepScheduleCore::Action action) {
    switch (action) {
        case SleepScheduleCore::Action::EnterDim: {
            // "dim to about 20%" — if the configured awake brightness is
            // already at or below that, halve it instead so there's still
            // a visible step down before the full off that follows.
            uint8_t dimPct = brightnessPct <= 20 ? brightnessPct / 2 : 20;
            if (dimPct == 0) dimPct = 1;
            Backlight_Module::setPercent(dimPct);
            break;
        }
        case SleepScheduleCore::Action::EnterOff:
            Backlight_Module::setPercent(0);
            break;
        case SleepScheduleCore::Action::WakeToAwake:
            Backlight_Module::setPercent(brightnessPct);
            break;
        case SleepScheduleCore::Action::None:
            break;
    }
}

void loadPrefs() {
    Preferences prefs;
    prefs.begin(kNamespace, true);
    cfg.idleTimeoutMin = snapToValidTimeout(prefs.getUChar("idleMin", 15));
    brightnessPct = prefs.getUChar("brightPct", 100);
    bool legacyNightEnabled = prefs.getBool("nightOn", false);
    cfg.nightStartH = prefs.getUChar("nightStart", 22);
    cfg.nightEndH = prefs.getUChar("nightEnd", 7);
    bool hasModeKey = prefs.isKey("mode");
    uint8_t rawMode = prefs.getUChar("mode", 0);
    prefs.end();
    if (brightnessPct < 1) brightnessPct = 1;
    if (brightnessPct > 100) brightnessPct = 100;
    if (cfg.nightStartH > 23) cfg.nightStartH = 23;
    if (cfg.nightEndH > 23) cfg.nightEndH = 7;

    if (hasModeKey) {
        cfg.mode = rawMode <= (uint8_t)Mode::Schedule ? (Mode)rawMode : Mode::Timeout;
    } else {
        // Migration for a badge that already had settings from before this
        // ticket (Nexus 5532d64a's independent toggles): infer the mode
        // that reproduces its old behavior rather than silently resetting
        // everyone to Timeout.
        if (legacyNightEnabled) cfg.mode = Mode::Schedule;
        else if (cfg.idleTimeoutMin == 0) cfg.mode = Mode::AlwaysOn;
        else cfg.mode = Mode::Timeout;
    }
}

const char* modeToString(Mode m) {
    switch (m) {
        case Mode::AlwaysOn: return "always_on";
        case Mode::Schedule: return "schedule";
        default: return "timeout";
    }
}

bool stringToMode(const char* s, Mode& out) {
    if (!s) return false;
    if (!strcmp(s, "always_on")) { out = Mode::AlwaysOn; return true; }
    if (!strcmp(s, "timeout")) { out = Mode::Timeout; return true; }
    if (!strcmp(s, "schedule")) { out = Mode::Schedule; return true; }
    return false;
}

// Interim config entry point, same reasoning as HomeAssistantClient's
// /ha-config: until the on-badge config page (Nexus 06dd5936 item 3)
// exists, this JSON route on UsageServer's shared listener is how the
// badge config page — or, per this ticket, badge-console-host's "night
// mode" setting acting as a remote control for the same thing (Nexus
// fc835411) — reads and writes these settings. Same shared device token
// as /ha-config and /ha-status.
void handleSleepConfigGet() {
    WebServer& server = UsageServer::httpServer();
    if (!AuthToken::requireValid(server)) return;

    JsonDocument doc;
    doc["mode"] = modeToString(cfg.mode);
    doc["idleTimeoutMin"] = cfg.idleTimeoutMin;
    doc["brightnessPct"] = brightnessPct;
    // Nexus 5dfe58df follow-up: "nightEnabled" no longer gates anything —
    // the window is always enforced once configured. Reported here as
    // "is a real (non-degenerate) window configured" so this field stays
    // truthful for the /sleep-config back-compat shape.
    doc["nightEnabled"] = cfg.nightStartH != cfg.nightEndH;
    doc["nightStartHour"] = cfg.nightStartH;
    doc["nightEndHour"] = cfg.nightEndH;
    doc["asleep"] = rt.state != SleepScheduleCore::BacklightState::Awake;
    doc["backlightOff"] = rt.state == SleepScheduleCore::BacklightState::Off;

    String out;
    serializeJson(doc, out);
    server.send(200, "application/json", out);
}

// Every field optional — a caller can post just {"brightnessPct":60}
// without first reading back the other three. Missing fields keep their
// current value.
void handleSleepConfigPost() {
    WebServer& server = UsageServer::httpServer();
    if (!AuthToken::requireValid(server)) return;

    JsonDocument doc;
    DeserializationError err = deserializeJson(doc, server.arg("plain"));
    if (err) {
        server.send(400, "text/plain", "invalid JSON body");
        return;
    }

    setIdleTimeoutMinutes(doc["idleTimeoutMin"] | cfg.idleTimeoutMin);
    setBrightnessPercent(doc["brightnessPct"] | brightnessPct);
    setNightSchedule(
        doc["nightEnabled"] | (cfg.nightStartH != cfg.nightEndH),
        doc["nightStartHour"] | cfg.nightStartH,
        doc["nightEndHour"] | cfg.nightEndH);

    // Applied last so an explicit "mode" field always wins over whatever
    // setNightSchedule()'s legacy nightEnabled inference just did above.
    Mode explicitMode;
    if (stringToMode(doc["mode"] | (const char*)nullptr, explicitMode)) {
        setMode(explicitMode);
    }

    server.send(200, "text/plain", "ok");
}

} // namespace

void begin(uint8_t blPin) {
    Backlight_Module::begin(blPin);
    loadPrefs();
    rt = SleepScheduleCore::RuntimeState{};
    rt.lastActivityMs = millis();
    Backlight_Module::setPercent(brightnessPct);

    UsageServer::httpServer().on("/sleep-config", HTTP_GET, handleSleepConfigGet);
    UsageServer::httpServer().on("/sleep-config", HTTP_POST, handleSleepConfigPost);
}

void tick() {
    uint32_t now = millis();
    int hour = 0;
    bool synced = ConsoleClock::currentHour24(hour);
    applyAction(SleepScheduleCore::tick(cfg, rt, now, hour, synced, kDimDurationMs));
}

void noteActivity() {
    uint32_t now = millis();
    int hour = 0;
    bool synced = ConsoleClock::currentHour24(hour);
    bool wasAsleep = SleepScheduleCore::noteActivity(cfg, rt, now, hour, synced, kNightWakeMs);
    if (wasAsleep) Backlight_Module::setPercent(brightnessPct);
}

bool isAsleep() { return rt.state != SleepScheduleCore::BacklightState::Awake; }
bool isBacklightOff() { return rt.state == SleepScheduleCore::BacklightState::Off; }

void setMode(Mode newMode) {
    cfg.mode = newMode;
    Preferences prefs;
    prefs.begin(kNamespace, false);
    prefs.putUChar("mode", (uint8_t)newMode);
    prefs.end();

    // Switching modes is itself activity — e.g. picking AlwaysOn from a
    // dimmed Timeout screen must light it back up immediately rather than
    // waiting for tick() to notice on its next pass. Nexus 5dfe58df
    // follow-up: this used to also force-clear the night-enabled flag,
    // which is exactly what let a mode switch away from Schedule silently
    // disable the night window from then on — setMode() no longer touches
    // night settings at all; only setNightSchedule() does.
    rt.offDueToNight = false;
    rt.nightOverrideUntilMs = 0;
    if (newMode == Mode::AlwaysOn || rt.state != SleepScheduleCore::BacklightState::Awake) {
        rt.state = SleepScheduleCore::BacklightState::Awake;
        rt.lastActivityMs = millis();
        Backlight_Module::setPercent(brightnessPct);
    }
}

Mode mode() { return cfg.mode; }

void setIdleTimeoutMinutes(uint8_t minutes) {
    cfg.idleTimeoutMin = snapToValidTimeout(minutes);
    Preferences prefs;
    prefs.begin(kNamespace, false);
    prefs.putUChar("idleMin", cfg.idleTimeoutMin);
    prefs.end();
}

uint8_t idleTimeoutMinutes() { return cfg.idleTimeoutMin; }

void setBrightnessPercent(uint8_t percent, bool persist) {
    if (percent < 1) percent = 1;
    if (percent > 100) percent = 100;
    brightnessPct = percent;
    if (rt.state == SleepScheduleCore::BacklightState::Awake) Backlight_Module::setPercent(brightnessPct);
    if (persist) {
        Preferences prefs;
        prefs.begin(kNamespace, false);
        prefs.putUChar("brightPct", brightnessPct);
        prefs.end();
    }
}

uint8_t brightnessPercent() { return brightnessPct; }

void setNightSchedule(bool enabled, uint8_t startHour24, uint8_t endHour24) {
    // Nexus 5dfe58df follow-up: `enabled` no longer gates the window (see
    // SleepManager.h) — the only way to make the window inactive is a
    // degenerate start==end, same rule inNightWindow() already applies.
    // An explicit enabled=false here (back-compat /sleep-config shape)
    // collapses to that degenerate form rather than tracking a second,
    // separately-stored flag the mode-switch bug showed is too easy to
    // leave stale.
    uint8_t startH = startHour24 > 23 ? 23 : startHour24;
    uint8_t endH = endHour24 > 23 ? 23 : endHour24;
    if (!enabled) endH = startH;
    cfg.nightStartH = startH;
    cfg.nightEndH = endH;
    Preferences prefs;
    prefs.begin(kNamespace, false);
    prefs.putBool("nightOn", enabled); // legacy key, read only by loadPrefs()'s pre-mode-picker migration path
    prefs.putUChar("nightStart", cfg.nightStartH);
    prefs.putUChar("nightEnd", cfg.nightEndH);
    prefs.end();

    // Back-compat for /sleep-config callers (and the badge-console-host
    // "night mode" remote per the original 5532d64a comment) that still
    // speak the old enabled/disabled shape rather than the new mode
    // picker: flipping this switch still moves the mode picker too, so a
    // caller who only ever used the old shape still sees a sensible
    // daytime behavior (AlwaysOn-like while configuring a schedule).
    //
    // Only call setMode() when the mode is actually changing — setMode()
    // unconditionally clears any in-progress night wake override, so if a
    // caller posts an unrelated field (e.g. {"brightnessPct":60}) while
    // Schedule mode is already active and a tap just woke the screen for
    // the night, re-asserting "enabled=true" here must not cut that wake
    // window short (Nexus 5dfe58df QA finding).
    if (enabled) {
        if (cfg.mode != Mode::Schedule) setMode(Mode::Schedule);
    } else if (cfg.mode == Mode::Schedule) {
        setMode(Mode::Timeout);
    }
}

bool nightScheduleEnabled() { return cfg.nightStartH != cfg.nightEndH; }
uint8_t nightScheduleStartHour() { return cfg.nightStartH; }
uint8_t nightScheduleEndHour() { return cfg.nightEndH; }

bool inNightWindow() {
    int hour = 0;
    bool synced = ConsoleClock::currentHour24(hour);
    return SleepScheduleCore::inNightWindow(cfg, hour, synced);
}

} // namespace SleepManager
