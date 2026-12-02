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
//
// Nexus b6e31c9b (2.5.0, 06:20 CT panic on opening Settings): every entry
// above was written by a deliberate ESP.restart() call site that chose to
// call record() on its way down. A hardware panic/task-watchdog reset never
// reaches any of those call sites — execution just stops — so it never
// showed up here at all, even though it's exactly the case this log exists
// to catch. recordIfAbnormalBoot() (called from begin()) closes that gap by
// checking esp_reset_reason() itself and synthesizing an entry from the
// last heap/uptime snapshot noteAlive() left in RTC memory, instead of
// relying on the crashed code to have recorded anything on its way out.
namespace ResetLog {

// Call once from setup(), before anything that might restart the badge.
// Cheap: opens/reads/closes NVS once, no ongoing cost. Also checks whether
// THIS boot followed a panic/watchdog reset and, if so, synthesizes a
// history entry for it (see recordIfAbnormalBoot() below) — callers don't
// need to do anything extra to get panics recorded.
void begin();

// Call immediately before every ESP.restart()/esp_restart() call site in
// this firmware, with a short fixed string identifying which call site it
// was (e.g. "netwd-disconnected-5min"). Records reason + current uptime +
// current free/min-free heap (the heap levels right before the restart,
// not after — the only moment those numbers can answer "was this heap
// exhaustion").  Overwrites the oldest of 5 ring slots.
void record(const char* reason);

// Call once per loop() iteration (cheap: two ESP.getFreeHeap()-class reads
// and a millis(), no I/O). Keeps an RTC-memory snapshot of "what the heap
// and uptime looked like as of the last time we know code was still
// running" so that if the NEXT thing to happen is a panic/watchdog reset —
// which never gets a chance to call record() itself — begin() still has
// something better than "whatever the fresh post-reboot heap looks like"
// to record. Survives a software reset (RTC memory); does not survive a
// power cycle, which is fine, since a power-cycled boot has nothing to
// report anyway.
void noteAlive();

// Up to 5 most-recent record() (or synthesized panic) entries, newest
// first, one per line, formatted for the plain-text root page. Empty
// string if none recorded yet (e.g. a brand-new badge, or one that's only
// ever been power-cycled).
String historyText();

// Nexus b6e31c9b follow-up (12:49 CT investigation): noteAlive() above
// snapshots heap/uptime from the UI task's loop(), but the periodic
// TLS+JSON fetches that are the leading heap-exhaustion suspect
// (FeedClient::fetchWeather/fetchStock/fetchSport, HomeAssistantClient's
// entity-state polling) run on ActionWorker's separate task — a panic on
// either task resets the whole SoC, so "was a heap-heavy fetch in flight
// on the OTHER task when this panicked" is exactly the thing noteAlive()
// alone can't answer. ActionScope tags "what's running" in its own RTC
// slot for the scope's lifetime; recordIfAbnormalBoot() reads it back
// alongside the heap snapshot.
//
// RAII, not a manual set/clear pair: every fetch function this wraps has
// multiple early-return paths (bad HTTP code, bad JSON, short-circuit
// guards), and a dtor-based clear can't be skipped by any of them the way
// a call before each individual return could be. Construct it right
// before the network/allocation-heavy work starts, as a local; let it
// go out of scope normally.
class ActionScope {
public:
    explicit ActionScope(const char* tag);
    ~ActionScope();
    ActionScope(const ActionScope&) = delete;
    ActionScope& operator=(const ActionScope&) = delete;
};

// Nexus b6e31c9b round 3 (live 2.5.2 caught a real "panic-wdt (uptime 0s,
// heap 0/0 free/min)" entry — noteAlive() never ran, so recordIfAbnormalBoot()
// had nothing to report beyond "it was zero": either this boot's RTC domain
// started fresh, or setup() panicked before loop() ever ran, and the two
// look identical today). Call once from setup(), at each named checkpoint
// (e.g. "boot:wifi" right before WiFiProvisioning::begin(), which runs in a
// window before NetWatchdog::begin() has armed any task watchdog on this
// task — a slow/wedged Wi-Fi connect there is the leading suspect for that
// entry) and once more as "loop" from the top of loop(), so the NEXT
// zero-heap panic says which setup() stage it never got past instead of
// just "uptime 0". Same RTC_DATA_ATTR survives-a-software-reset reasoning as
// noteAlive() above; same best-effort caveat (stale from a prior crash,
// never wrong) applies when nothing marked a phase at all yet.
void markBootPhase(const char* phase);

} // namespace ResetLog
