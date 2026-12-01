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

uint8_t idleTimeoutMin = 15; // ticket default
uint8_t brightnessPct = 100;
bool nightEnabled = false;
uint8_t nightStartH = 23;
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

bool inNightWindow() {
    if (!nightEnabled || nightStartH == nightEndH) return false;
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
    nightStartH = prefs.getUChar("nightStart", 23);
    nightEndH = prefs.getUChar("nightEnd", 7);
    prefs.end();
    if (brightnessPct < 1) brightnessPct = 1;
    if (brightnessPct > 100) brightnessPct = 100;
    if (nightStartH > 23) nightStartH = 23;
    if (nightEndH > 23) nightEndH = 7;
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
        if (offDueToNight && !inNightWindow()) {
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

    // state == Awake
    bool night = inNightWindow();
    bool nightOverrideActive = night && nightOverrideUntilMs != 0;

    if (nightOverrideActive) {
        if ((int32_t)(now - nightOverrideUntilMs) >= 0) {
            offDueToNight = true;
            enterDim(now);
        }
        return;
    }
    if (night) {
        // Night window just started (or the prior 60s override already
        // elapsed above) with no fresh tap to extend it — screen goes
        // dark for the night "regardless of activity", no idle grace.
        offDueToNight = true;
        enterDim(now);
        return;
    }

    if (idleTimeoutMin == 0) return; // "Never", and it's not night time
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
        // awake during that 60s window must NOT push the deadline out
        // again, or the screen would stay lit indefinitely under repeated
        // taps — "regardless of activity" is the whole point of the
        // schedule.
        offDueToNight = false;
        Backlight_Module::setPercent(brightnessPct);
        nightOverrideUntilMs = inNightWindow() ? now + kNightWakeMs : 0;
    }
}

bool isAsleep() { return state != State::Awake; }
bool isBacklightOff() { return state == State::Off; }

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
}

bool nightScheduleEnabled() { return nightEnabled; }
uint8_t nightScheduleStartHour() { return nightStartH; }
uint8_t nightScheduleEndHour() { return nightEndH; }

} // namespace SleepManager
