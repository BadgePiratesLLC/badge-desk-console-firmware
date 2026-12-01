#include "Console/ConsoleClock.h"
#include "Console/AuthToken.h"
#include <Arduino.h>
#include <time.h>

namespace ConsoleClock {

namespace {
// Any epoch below this (2023-11-14) is "never synced" — the device's RTC
// sits near 1970 until SNTP lands, and this threshold is comfortably below
// any real deployment date without being close enough to today to risk a
// false positive from clock drift.
constexpr time_t kSyncedThresholdEpoch = 1700000000;
} // namespace

void begin(const char* ntpServer) {
    // Fixed US Central (Nexus 7175f3fc item 4: "hard-code Central for
    // now"). configTzTime() only schedules the SNTP exchange; it doesn't
    // block waiting for a reply, so this is safe to call right after Wi-Fi
    // connects without stalling boot.
    configTzTime("CST6CDT,M3.2.0,M11.1.0", ntpServer);
}

bool formatTime(char* buf, size_t len) {
    time_t now = time(nullptr);
    if (now < kSyncedThresholdEpoch) {
        snprintf(buf, len, "--:--");
        return false;
    }

    // Best-effort token-age anchor (AuthToken::tokenAgeSeconds): the first
    // tick after the clock actually syncs is the earliest honest "now" this
    // device has ever had, so hand it over once — a no-op every tick after
    // the first successful one.
    AuthToken::noteClockSyncedAt((uint32_t)now);

    struct tm local;
    localtime_r(&now, &local);
    int hour12 = local.tm_hour % 12;
    if (hour12 == 0) hour12 = 12;
    snprintf(buf, len, "%d:%02d %s", hour12, local.tm_min, local.tm_hour < 12 ? "AM" : "PM");
    return true;
}

bool currentHour24(int& hour) {
    time_t now = time(nullptr);
    if (now < kSyncedThresholdEpoch) return false;
    struct tm local;
    localtime_r(&now, &local);
    hour = local.tm_hour;
    return true;
}

} // namespace ConsoleClock
