#pragma once
#include <Arduino.h>

// Nexus 453b2f9b round 2 (Jared, 21:48): the first NetWatchdog round (round
// 1, v2.4.5) stopped the badge needing a power cycle, but it also means the
// only trace of *why* it rebooted is whatever reset_reason the CURRENT boot
// reports — the moment it reboots again, that's gone. Jared's uptime
// readback (182s at 13:13 CT, then 38s at 15:46:30 CT) proves it kept
// happening; there was no way to tell "disconnected-5min" apart from
// "hang-10min" apart from a manual OTA/factory-reset apart from a genuine
// crash, after the fact.
//
// RTC memory (not NVS) would survive a software reset but not a power
// cycle — exactly backwards from what's useful here: a power cycle is the
// one reset a human caused on purpose and doesn't need explaining, while
// every unattended reset does. NVS persists across both, so a cursor + 5
// slots here outlives however many software resets happen between anyone
// actually looking at the root page.
namespace ResetLog {

// Call once from setup(), before anything that might restart the badge.
// Cheap: opens/reads/closes NVS once, no ongoing cost.
void begin();

// Call immediately before every ESP.restart()/esp_restart() call site in
// this firmware, with a short fixed string identifying which call site it
// was (e.g. "netwd-disconnected-5min"). Records reason + current uptime +
// current free/min-free heap (the heap levels right before the restart,
// not after — the only moment those numbers can answer "was this heap
// exhaustion").  Overwrites the oldest of 5 ring slots.
void record(const char* reason);

// Up to 5 most-recent record() entries, newest first, one per line,
// formatted for the plain-text root page. Empty string if none recorded
// yet (e.g. a brand-new badge, or one that's only ever been power-cycled).
String historyText();

} // namespace ResetLog
