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
constexpr uint32_t kNightWakeMs = 60000;   // "a tap still wakes it for 1 min" during the night window
constexpr uint8_t kValidTimeouts[] = {0, 1, 5, 15, 30, 60};
constexpr size_t kValidTimeoutCount = sizeof(kValidTimeouts) / sizeof(kValidTimeouts[0]);

enum class State { Awake, Dimmed, Off };

State state = State::Awake;
uint32_t lastActivityMs = 0;
uint32_t dimStartedMs = 0;
// 0 = no active night override; otherwise the millis() deadline a
// night-window wake (triggered by a tap) stays awake until, regardless of
// further activity — see tick()'s Awake/night branch.
uint32_t nightOverrideUntilMs = 0;
// True iff the current Dimmed/Off state was entered because of the night
// schedule rather than the idle timeout. Lets tick() tell the two apart so
// a night-induced sleep can clear itself the instant the window ends,
// without waiting for a tap — an idle-timeout sleep never does that.
bool offDueToNight = false;

Mode currentMode = Mode::Timeout; // overwritten by loadPrefs()/migration below
uint8_t idleTimeoutMin = 15; // ticket default
uint8_t brightnessPct = 100;
bool nightEnabled = false;
uint8_t nightStartH = 22; // Nexus 5dfe58df default: day 07:00-22:00
uint8_t nightEndH = 7;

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

bool inNightWindowImpl() {
    if (currentMode != Mode::Schedule || nightStartH == nightEndH) return false;
    int hour;
    // Clock not synced yet: never force the screen off on a bogus
    // pre-epoch "midnight" — see ConsoleClock::currentHour24()'s own doc.
    if (!ConsoleClock::currentHour24(hour)) return false;
    if (nightStartH < nightEndH) return hour >= nightStartH && hour < nightEndH;
    return hour >= nightStartH || hour < nightEndH; // wraps midnight, e.g. 23 -> 7
}

void enterDim(uint32_t now) {
    state = State::Dimmed;
    dimStartedMs = now;
    // "dim to about 20%" — if the configured awake brightness is already
    // at or below that, halve it instead so there's still a visible step
    // down before the full off that follows.
    uint8_t dimPct = brightnessPct <= 20 ? brightnessPct / 2 : 20;
    if (dimPct == 0) dimPct = 1;
    Backlight_Module::setPercent(dimPct);
}

void enterOff() {
    state = State::Off;
    Backlight_Module::setPercent(0);
}

void loadPrefs() {
    Preferences prefs;
    prefs.begin(kNamespace, true);
    idleTimeoutMin = snapToValidTimeout(prefs.getUChar("idleMin", 15));
    brightnessPct = prefs.getUChar("brightPct", 100);
    nightEnabled = prefs.getBool("nightOn", false);
    nightStartH = prefs.getUChar("nightStart", 22);
    nightEndH = prefs.getUChar("nightEnd", 7);
    bool hasModeKey = prefs.isKey("mode");
    uint8_t rawMode = prefs.getUChar("mode", 0);
    prefs.end();
    if (brightnessPct < 1) brightnessPct = 1;
    if (brightnessPct > 100) brightnessPct = 100;
    if (nightStartH > 23) nightStartH = 23;
    if (nightEndH > 23) nightEndH = 7;

    if (hasModeKey) {
        currentMode = rawMode <= (uint8_t)Mode::Schedule ? (Mode)rawMode : Mode::Timeout;
    } else {
        // Migration for a badge that already had settings from before this
        // ticket (Nexus 5532d64a's independent toggles): infer the mode
        // that reproduces its old behavior rather than silently resetting
        // everyone to Timeout.
        if (nightEnabled) currentMode = Mode::Schedule;
        else if (idleTimeoutMin == 0) currentMode = Mode::AlwaysOn;
        else currentMode = Mode::Timeout;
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
    doc["mode"] = modeToString(currentMode);
    doc["idleTimeoutMin"] = idleTimeoutMin;
    doc["brightnessPct"] = brightnessPct;
    doc["nightEnabled"] = nightEnabled;
    doc["nightStartHour"] = nightStartH;
    doc["nightEndHour"] = nightEndH;
    doc["asleep"] = state != State::Awake;
    doc["backlightOff"] = state == State::Off;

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

    setIdleTimeoutMinutes(doc["idleTimeoutMin"] | idleTimeoutMin);
    setBrightnessPercent(doc["brightnessPct"] | brightnessPct);
    setNightSchedule(
        doc["nightEnabled"] | nightEnabled,
        doc["nightStartHour"] | nightStartH,
        doc["nightEndHour"] | nightEndH);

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
    state = State::Awake;
    lastActivityMs = millis();
    nightOverrideUntilMs = 0;
    Backlight_Module::setPercent(brightnessPct);

    UsageServer::httpServer().on("/sleep-config", HTTP_GET, handleSleepConfigGet);
    UsageServer::httpServer().on("/sleep-config", HTTP_POST, handleSleepConfigPost);
}

void tick() {
    uint32_t now = millis();

    if (state == State::Off || state == State::Dimmed) {
        // A night-induced sleep clears itself the moment the window ends —
        // the schedule means "dark during these hours," not "dark until
        // someone taps it." An idle-timeout sleep (offDueToNight == false)
        // is unaffected and still waits for a tap.
        if (offDueToNight && !inNightWindowImpl()) {
            offDueToNight = false;
            state = State::Awake;
            lastActivityMs = now;
            nightOverrideUntilMs = 0;
            Backlight_Module::setPercent(brightnessPct);
            return;
        }
    }

    if (state == State::Off) return; // waiting for a touch; nothing to drive

    if (state == State::Dimmed) {
        if (now - dimStartedMs >= kDimDurationMs) enterOff();
        return;
    }

    // state == Awake. Mode::AlwaysOn never dims, period — not even at
    // night, and not from idling — so there's nothing left to check.
    if (currentMode == Mode::AlwaysOn) return;

    if (currentMode == Mode::Schedule) {
        bool night = inNightWindowImpl();
        bool nightOverrideActive = night && nightOverrideUntilMs != 0;

        if (nightOverrideActive) {
            if ((int32_t)(now - nightOverrideUntilMs) >= 0) {
                offDueToNight = true;
                enterDim(now);
            }
            return;
        }
        if (night) {
            // Night window just started (or the prior wake override already
            // elapsed above) with no fresh tap to extend it — screen goes
            // dark for the night "regardless of activity", no idle grace.
            offDueToNight = true;
            enterDim(now);
        }
        // Daytime in Schedule mode behaves exactly like AlwaysOn: no idle
        // timeout applies, so Kevin's desk console doesn't go dark on him
        // mid-afternoon just because idleTimeoutMin is also set for the
        // nightly wake window.
        return;
    }

    // currentMode == Mode::Timeout
    if (idleTimeoutMin == 0) return; // "Never" (shouldn't happen — UI maps this to AlwaysOn — but stay safe)
    uint32_t timeoutMs = (uint32_t)idleTimeoutMin * 60000UL;
    if (now - lastActivityMs >= timeoutMs) {
        offDueToNight = false;
        enterDim(now);
    }
}

void noteActivity() {
    uint32_t now = millis();
    lastActivityMs = now;
    bool wasAsleep = state != State::Awake;
    state = State::Awake;
    if (wasAsleep) {
        // Only the tap that actually wakes the badge grants the
        // night-window override deadline. Further activity while already
        // awake during that window must NOT push the deadline out again,
        // or the screen would stay lit indefinitely under repeated taps —
        // "regardless of activity" is the whole point of the schedule.
        // Nexus 5dfe58df: the window length is idleTimeoutMinutes()
        // (default 15 min), not a fixed 60s — it's the same "timeout"
        // value Mode::Timeout uses, just applied to the post-wake grace
        // period instead of the idle-to-sleep period.
        offDueToNight = false;
        Backlight_Module::setPercent(brightnessPct);
        uint32_t wakeMs = idleTimeoutMin > 0 ? (uint32_t)idleTimeoutMin * 60000UL : kNightWakeMs;
        nightOverrideUntilMs = inNightWindowImpl() ? now + wakeMs : 0;
    }
}

bool isAsleep() { return state != State::Awake; }
bool isBacklightOff() { return state == State::Off; }

void setMode(Mode newMode) {
    currentMode = newMode;
    nightEnabled = (newMode == Mode::Schedule); // keep the legacy /sleep-config field truthful
    Preferences prefs;
    prefs.begin(kNamespace, false);
    prefs.putUChar("mode", (uint8_t)newMode);
    prefs.putBool("nightOn", nightEnabled);
    prefs.end();

    // Switching modes is itself activity — e.g. picking AlwaysOn from a
    // dimmed Timeout screen must light it back up immediately rather than
    // waiting for tick() to notice on its next pass, and switching INTO
    // Schedule must not inherit a stale night override deadline from
    // whatever mode was active a moment ago.
    offDueToNight = false;
    nightOverrideUntilMs = 0;
    if (newMode == Mode::AlwaysOn || state != State::Awake) {
        state = State::Awake;
        lastActivityMs = millis();
        Backlight_Module::setPercent(brightnessPct);
    }
}

Mode mode() { return currentMode; }

void setIdleTimeoutMinutes(uint8_t minutes) {
    idleTimeoutMin = snapToValidTimeout(minutes);
    Preferences prefs;
    prefs.begin(kNamespace, false);
    prefs.putUChar("idleMin", idleTimeoutMin);
    prefs.end();
}

uint8_t idleTimeoutMinutes() { return idleTimeoutMin; }

void setBrightnessPercent(uint8_t percent, bool persist) {
    if (percent < 1) percent = 1;
    if (percent > 100) percent = 100;
    brightnessPct = percent;
    if (state == State::Awake) Backlight_Module::setPercent(brightnessPct);
    if (persist) {
        Preferences prefs;
        prefs.begin(kNamespace, false);
        prefs.putUChar("brightPct", brightnessPct);
        prefs.end();
    }
}

uint8_t brightnessPercent() { return brightnessPct; }

void setNightSchedule(bool enabled, uint8_t startHour24, uint8_t endHour24) {
    nightEnabled = enabled;
    nightStartH = startHour24 > 23 ? 23 : startHour24;
    nightEndH = endHour24 > 23 ? 23 : endHour24;
    Preferences prefs;
    prefs.begin(kNamespace, false);
    prefs.putBool("nightOn", nightEnabled);
    prefs.putUChar("nightStart", nightStartH);
    prefs.putUChar("nightEnd", nightEndH);
    prefs.end();

    // Back-compat for /sleep-config callers (and the badge-console-host
    // "night mode" remote per the original 5532d64a comment) that still
    // speak the old enabled/disabled shape rather than the new mode
    // picker: flipping this switch has to actually change behavior, so it
    // drives the mode too. A caller that also sets mode explicitly in the
    // same request (new UI) just overwrites this right back.
    //
    // Only call setMode() when the mode is actually changing — setMode()
    // unconditionally clears any in-progress night wake override, so if a
    // caller posts an unrelated field (e.g. {"brightnessPct":60}) while
    // Schedule mode is already active and a tap just woke the screen for
    // the night, re-asserting "enabled=true" here must not cut that wake
    // window short (Nexus 5dfe58df QA finding).
    if (enabled) {
        if (currentMode != Mode::Schedule) setMode(Mode::Schedule);
    } else if (currentMode == Mode::Schedule) {
        setMode(Mode::Timeout);
    }
}

bool nightScheduleEnabled() { return nightEnabled; }
uint8_t nightScheduleStartHour() { return nightStartH; }
uint8_t nightScheduleEndHour() { return nightEndH; }

bool inNightWindow() { return inNightWindowImpl(); }

} // namespace SleepManager
