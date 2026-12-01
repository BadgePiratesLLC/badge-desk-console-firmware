#pragma once
#include <stddef.h>

// Header clock for the desk console tile grid (Nexus 7175f3fc item 4):
// Kevin asked for the header's "Cards" title to become the current time,
// large and left-aligned, hard-coded to US Central for now (host-settable
// timezone/12h-24h is future work).
//
// Deliberately its own tiny module rather than reusing src/QA/ntp_sync.cpp's
// NTPManager: that class is instantiated in src/main.cpp (the QA self-test
// firmware) with timezone "UTC" and feeds badge-registration/QA-result
// timestamps that must stay UTC — console_main.cpp is a different firmware
// image entirely (see platformio.ini's `[env:desk_console]`), so there's no
// shared global TZ to fight over, but keeping this separate also means a
// future second desk-console timezone setting can't accidentally change
// what any other module's timestamps mean.
namespace ConsoleClock {

// Starts background NTP sync (non-blocking) against the given server,
// fixed to US Central (CST6CDT, with the standard 2nd-Sunday-of-March /
// 1st-Sunday-of-November DST switchover). Call once, after Wi-Fi connects.
void begin(const char* ntpServer = "pool.ntp.org");

// Writes "8:20 AM" (12-hour, no leading zero on the hour) into buf, or
// "--:--" if NTP hasn't synced yet — never a bogus pre-epoch time like
// 12:00 AM or a 1970 date. Returns true if the clock is actually synced.
bool formatTime(char* buf, size_t len);

// Current local hour, 0-23 (US Central, same TZ formatTime() uses). Returns
// false (leaves hour untouched) until NTP has synced, same guard as
// formatTime() — callers that gate behavior on wall-clock hour (Nexus
// 5532d64a's night schedule) must not act on a bogus pre-epoch "midnight".
bool currentHour24(int& hour);

} // namespace ConsoleClock
