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
