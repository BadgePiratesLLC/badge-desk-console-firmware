# Changelog

All notable changes to the desk console firmware.

Format follows [Keep a Changelog](https://keepachangelog.com/en/1.1.0/).
Versioning is [semantic](https://semver.org/), with one hard constraint:

> **The OTA manifest encodes the version as a packed integer** — `1.1.1` becomes
> `111`, decoded by the client as `major = v/100`, `minor = (v/10)%10`,
> `patch = v%10`. **Minor and patch therefore cannot exceed 9.** `write_version.py`
> refuses to build a release the format cannot round-trip rather than publish a
> manifest that decodes to a different version than the one built.

## Release process

1. Update `BADGE_VERSION` in `include/Hardware/BadgeVersion.h`.
2. Add an entry here under a new version heading.
3. Merge to `main` — CI builds and verifies, but **does not publish**.
4. Tag the release: `git tag v2.5.0 && git push origin v2.5.0`.
   **The tag is what publishes to S3.** Publishing is a deliberate act, not a
   side effect of merging.
5. Firmware lands at `s3://bpotaupdates/DESK-N16R2/`.

---

## [2.5.1] — 2026-12-01

**Not yet tagged/published — see the note below.**

### Added (Nexus b6e31c9b — Jared's 06:20 CT readback: v2.5.0, uptime 58s,
"Last reset: panic/exception"; Kevin: "it crashed when I tried to go into
settings," intermittent, didn't recur on the very next attempt)
- **Panic/watchdog resets now show up in the restart history, not just
  deliberate `ESP.restart()` calls.** Every existing `ResetLog::record()`
  call site is a piece of code on its way to a clean restart choosing to
  log itself; a hardware panic or task-watchdog reset never reaches any of
  those call sites — execution just stops — so it never appeared in the
  history at all, even though that's exactly the case this log exists to
  catch. `ResetLog::noteAlive()`, called once per `loop()` iteration,
  keeps an RTC-memory snapshot (survives a software reset, not a power
  cycle) of free/min-free heap and uptime; `ResetLog::begin()` now checks
  `esp_reset_reason()` on every boot and, if it says this boot followed
  `ESP_RST_PANIC`/`ESP_RST_TASK_WDT`/`ESP_RST_INT_WDT`/`ESP_RST_WDT` (the
  same four reasons `otaBootLoopGuardTripped()` already treats as
  abnormal), synthesizes a history entry from that snapshot instead of
  needing the crashed code to have recorded anything.
- The entry format gained an optional 5th field for a crash backtrace PC
  (`reason|uptimeMs|freeHeap|minFreeHeap|pc`); `historyText()` reads both
  the old 4-field and new 5-field shape so a badge's existing NVS history
  survives the OTA. **The PC itself is not populated yet** — capturing it
  needs `esp_core_dump`-to-RTC, which means an `sdkconfig` change this
  session couldn't verify is boot-safe without hardware (this board has a
  specific prior incident, Nexus 71d79183, where an unverified low-level
  flash-mode change boot-looped it). Follow-up, needs a hardware
  build/flash/verify cycle.

### Investigated, not yet resolved — the actual panic
Jared's three suspects for *why* it panics were: the 4-tab `lv_tabview`
(PR #40) burst-allocating on a fragmented heap, an unchecked NULL from
`lv_mem`, or the Device tab's new rows touching state from another task.
Built a native-sim harness (`sim/`, links the real `CardApp.cpp`) that
seeds realistic card/icon load and cycles Settings↔Grid, all 4 tabs, 300
times in a row — LVGL's own internal 64KB pool (`lv_mem_monitor`) never
drops below 46% free and shows zero fragmentation growth across every
cycle: no leak, no burst anywhere near exhausting it. Also checked every
getter `buildSettings()` calls (Wi-Fi SSID/IP, `HomeAssistantClient::
configured()/connected()`, `OtaWorker::checkInFlight()/availableVersion()`)
— all are static/cached reads, none block on network I/O, ruling out "a
slow call inside Settings trips the 20s hardware task watchdog" too.

That rules out LVGL's own allocator and a Settings-triggered WDT stall as
the cause — but doesn't explain the ESP32 **system** heap drop Jared
flagged (min-free ~110KB on 2.4.9, 41,860B by 2.5.0), which this desktop
sim can't model (no Wi-Fi/lwIP/TLS stack). That drop, not the LVGL pool,
is the more likely real suspect; finding it needs either a recurrence on
real hardware (now that this release would actually record it) or a
heap-readback probe run on the device itself. No hardware access this
session — **does not close Nexus b6e31c9b**, and per that ticket, this
build must not be tagged/published until the actual panic is found and
fixed, not just made loggable.

### Added, second pass — tag what was running when it panicked
`buildSettings()` itself is ruled out above, but it isn't the only thing
running: `FeedClient::fetchWeather/fetchStock/fetchSport` (TLS + a
self-sizing ArduinoJson `JsonDocument`, on intervals as tight as 60s) and
`HomeAssistantClient::fetchEntityState/callService` all run on
`ActionWorker`'s own FreeRTOS task — a different task than the UI task
that opens Settings, but the same shared heap. A panic resets the whole
SoC regardless of which task triggered it, so a transient heap spike from
one of these overlapping with a Settings open on the other task/core is a
live hypothesis this session's sim (UI-only, no network stack) can't
distinguish from "Settings itself is fine, something else emptied the
tank right before Kevin tapped Settings." `ResetLog::ActionScope`
(RAII, one line per call site) tags a short string in the same RTC slot
`noteAlive()` already uses; `recordIfAbnormalBoot()` now includes it in
the synthesized panic entry. `OTA::getAvailableVersion()`'s own periodic
manifest check (6h interval, far less likely given it) got the same tag
for completeness. **Still not a fix** — this only makes the *next* panic
tell us whether a feed/HA/OTA fetch was in flight when it happened.

### Added, third pass — tag which setup() checkpoint we last passed
This build (an earlier commit on this same branch, bumped to 2.5.2 by a
separate OTA-publish-script test, Nexus caedb1c0) is live on Kevin's
console and already caught a real entry: `panic-wdt (uptime 0s, heap 0/0
free/min)`. Heap/uptime both zero means `noteAlive()` never ran even once
this power cycle — either a fresh RTC domain, or (the more interesting
case) a panic during `setup()` itself, before `loop()` ever started. Both
look identical today, and `setup()` has exactly one stretch — from
`WiFiProvisioning::begin()` until `NetWatchdog::begin()` arms a task
watchdog on this task a few lines later — where nothing feeds any
watchdog at all. `tryConnect()`'s blocking `delay(250)` loop there can run
up to `kBootConnectAttempts * kStationConnectTimeoutMs` (2×15s today) if
the saved network is slow to answer; a wedge anywhere in that window is
the leading suspect for the "panic-wdt" classification specifically
(distinct from `panic-task-wdt`/`panic-int-wdt`, which can only fire once
a task watchdog is actually armed).

`ResetLog::markBootPhase()` tags a short string ("boot:wifi",
"boot:netwd", "boot:ota", "boot:ui-init") at each named `setup()`
checkpoint, same RTC-memory mechanism as `noteAlive()`/`ActionScope`, plus
"loop" once `loop()` itself starts so a later run-time panic doesn't keep
reporting a stale setup stage. `recordIfAbnormalBoot()` folds it into the
synthesized entry as an optional 7th field. **Still not a fix, and does
not explain the original 06:20 CT/58s-uptime Settings-tap panic this
ticket opened with** (that one got well past `loop()` before crashing) —
this is a second, newly-observed failure mode, not a resolution of the
first.

### Added, fourth pass — the heap/uptime snapshot was never surviving a panic at all
Codex's P2 on this PR's first commit (12-01 12:49 CT, unanswered until
now) is right, and it retires most of the "phase" reasoning two
paragraphs up: `RTC_DATA_ATTR` is reloaded from the firmware image's
zero-initializer on **every** reset that isn't a deep-sleep wake,
including panic/task-watchdog/interrupt-watchdog/WDT — not just a real
power cycle, which is what this file's comments (wrongly) assumed since
round 1. That means the live "panic-wdt (uptime 0s, heap 0/0 free/min)"
entry says nothing about *when* in boot it crashed — every synthesized
panic entry was always going to read zero, because `recordIfAbnormalBoot()`
runs after the reset that already wiped `s_lastAliveUptimeMs` and friends
back to their compiled initial value. The boot-phase instrumentation above
is still worth keeping (once this is fixed, it will actually mean
something), but the "boot:wifi window, 2×15s unfed `tryConnect()` loop"
theory is unconfirmed, not evidenced, by that one 0/0 entry — it was
never going to show anything else regardless of when the panic hit.

Switched every RTC snapshot this file keeps (`s_lastAliveUptimeMs/
FreeHeap/MinFreeHeap`, `s_lastActionTag`, `s_lastBootPhase`) from
`RTC_DATA_ATTR` to `RTC_NOINIT_ATTR`, which is genuinely never
re-initialized except by a true power-on/brownout — and even then it's
leftover garbage, not zero, so `s_rtcMagic` (a fixed constant,
`resetRtcStateIfColdBoot()`, called first thing in `begin()`) is what
tells a real cold boot's garbage apart from a real crash's real numbers.
Also worth noting for a separate ticket, **not fixed here**: `src/QA/
ota.cpp`'s `otaBootLoopGuardTripped()` has the identical bug in
`s_otaSoftResetStreak` (also `RTC_DATA_ATTR`) — a guard built specifically
to catch repeated panic/watchdog resets during OTA (Nexus 6c780ce2, after
the cd67e722 bricking incident) whose own streak counter gets wiped by
every one of the resets it exists to count, so it can never reach its
trip threshold from that failure mode. Flagged on Nexus b6e31c9b rather
than touched here — different file, different ticket's safety-critical
code, needs its own hardware-verified fix.

`pio run -e desk_console` clean, same RAM/Flash as before (42.8%/26.8%).
Once this ships and the *next* abnormal reset is captured, that entry's
heap/uptime (and boot phase, if it's a setup()-time crash) will finally
be the real pre-crash numbers — the first time since this log existed
that they will be.

### Fixed, fifth pass — `otaBootLoopGuardTripped()`'s own streak counter had the same bug (Nexus 51747f1a)
The `src/QA/ota.cpp` gap flagged (not fixed) two paragraphs up gets its own
fix here. `s_otaSoftResetStreak` was `RTC_DATA_ATTR`, reloaded from its
zero-initializer on every `ESP_RST_PANIC`/`ESP_RST_TASK_WDT`/
`ESP_RST_INT_WDT`/`ESP_RST_WDT` reset — the exact four reasons
`otaBootLoopGuardTripped()` exists to count. A real repeated-panic-during-
OTA boot loop (the `cd67e722` bricking incident this guard was built after,
Nexus 6c780ce2) could never trip it: each one of those resets wiped the
streak back to 0 before the next boot's call could see it above 0. The
guard only ever worked for a loop of clean `ESP.restart()` calls, which
reports `ESP_RST_SW` and happens to get re-incremented by the same call
site that reloads it.

Same fix as the pass above: `s_otaSoftResetStreak` (and a new
`s_otaRtcMagic`) are now `RTC_NOINIT_ATTR`, with
`otaResetRtcStateIfColdBoot()` telling a true power-on/brownout's leftover
garbage apart from a real mid-session streak before
`otaBootLoopGuardTripped()` reads or writes the counter.

`pio run -e desk_console` clean, same RAM/Flash as before (42.8%/26.8%).
**Not hardware-verified** — this is the same safety-critical boot-loop
code with real incident history (`71d79183`) as the backtrace-PC follow-up
above, and needs a build/flash/verify cycle on real hardware (ideally an
actual induced panic-during-OTA loop, not just a clean-reset smoke test)
before it ships. Gate `96837327` (desk console public release) should see
this land before release since it touches OTA safety margins.

## [2.5.0] — 2026-12-01

This repo is a split of `BadgePiratesLLC/QACode_27` (private monorepo) into
its own public repo — Nexus 1d01c372, Desk Console public release gate G1.
QACode_27 also carries the shared QA conference-badge self-test firmware and
unrelated CC13/CC15/other proprietary hardware work; this repo keeps only the
desk console firmware (`src/Console`) and the shared OTA/signing code it
links against (`src/QA/ota.cpp`, `ntp_sync.cpp`, `WiFi_Settings.cpp`).

Version number continues from QACode_27's shared counter (desk console was
at `2.5.0`/`250` there at the moment of the split) rather than resetting to
`1.0.0`, so a badge already in the field on `2.4.x`/`2.5.x` firmware still
sees this repo's future OTA publishes as newer, not older. History before
this point lives in QACode_27; it is not carried over here.

No functional changes in this release — file move only.
