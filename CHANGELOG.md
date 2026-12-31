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

## [Unreleased]

### Added (Nexus 799184b1 — a sent desktop is now actually drawn)
- The running desktop decides what the grid shows: only its tiles, in its order,
  with its tile colours (`DesktopView`, host-tested). Brightness and the night
  schedule it carries are applied on commit / go back and persist. A console
  that was never sent a desktop shows everything as before.
- `GET /desktop` reports `appliedRevision` and `shownTiles` (what is drawn);
  `GET /device` reports `desktopApplied`. The app confirms only on these.
- Settings: "Go back to previous desktop" moved from Device (right above
  Factory reset) to Display, next to a "Desktop" row naming the running one.

### Fixed (Nexus 7570e7e5 — large counts shown exactly, with commas)
- **No more `1.23457e+07`.** `UsageServer::copyJsonValue()` turned a JSON number
  into text with `%g` on a float (6 digits), so 12,345,678 was lost before it was
  drawn. Whole numbers are now formatted exactly (64-bit) with commas from 1,000
  up (`include/Console/NumberFormat.h`); fractions like a 67.45 sensor reading
  still go through `%g`. Text values from the host ("12,345,678", "24-17",
  "Sun 12:00") pass through untouched.
- **Detail page always shows the full number**, stepping the font 48 -> 28 -> 22
  -> 14 so "9,999,999,999 tok" fits the 320 px panel instead of being clipped at
  both edges.
- **Small tile shows the full number with commas** when it fits: first the unit
  ("tok") shrinks to 10 px, then it is dropped from the tile. Only if the full
  number still does not fit does it shorten to `12.3M` / `9.9B` (tap for the full
  number). A number is never cut off with "...". `parseWholeNumber()` now
  understands commas (2.6.1's strtod version rejected them, which is why a
  comma string from a new host was ellipsized on 2.6.1).
- Tests: `test/number_format_test.cpp` (includes the old `%g` code as the control
  that fails). Pictures for old/new firmware x old/new host:
  `docs/desk-console/7570e7e5/contact_sheet_old_vs_new.png`, rendered by
  `sim/` (headless LVGL, links the real `CardApp.cpp`).

### Fixed (Nexus 81b2e91a — CC13 board profile corrected against the board file)
- **CC13 `HAS_TOUCH` is now 1.** The CC13 KiCad board (`Project-CC13.kicad_pcb`,
  CactusCon13 repo) wires J3 (the display-module header) pins 10-13 to IO9
  (SCL), IO3 (RST), IO8 (SDA), IO7 (INT): the exact pins the FT6336U code
  uses. The touch chip is on the plug-in display module, so the main-board BOM
  has no touch line item, which is how the profile came to say 0. Touch worked
  anyway because nothing reads `HAS_TOUCH`: `console_main.cpp` probes I2C 0x38
  at boot. The flag now says what is true.
- **CC13 knob pins are A=IO40, B=IO48, push=IO20** (SW10 on the board). `pins.h`
  had A=45 (also a strapping pin). The CC13 values live in
  `board_profile_cc13.h`; `pins.h` only supplies defaults when a profile does
  not define them, so CC14/CC15 are unchanged.
- **CC13 knob is off by default (`HAS_ROTARY_ENCODER 0`).** It is not fitted on
  today's boards, and an unfitted encoder's inputs float. Build with
  `-D CC13_KNOB_FITTED` for a board that has it soldered.
- `test/board_profile_test.cpp` checks all of this at compile time, and CI runs it.

### Added (Nexus 10f4e073 — single-source-of-truth investigation)
- **Anti-rollback marker, ported from QACode_27 (`bdd810e2`).** Every
  `main`-line release here lacked the embedded `BPOTA-VERS-MARK` build
  marker and the version check in `otaDownloadVerifyAndFlash()` that
  refuses to activate a genuinely-signed-but-older image. That gap is
  *why* this repo has never actually shipped to the live console despite
  three attempts (2.5.3 split-repo stage, 2.5.4 TLS stage, now the screen
  mode picker in PR #4/`ce501005`): without the marker, any image this
  repo publishes under `DESK-N16R2` would be refused by a console already
  running a QACode_27 build that has it, and conversely a console that
  somehow booted an un-marked image from here would have no downgrade
  protection at all. Closing this is a precondition for this repo ever
  becoming the real OTA source for `s3://bpotaupdates/DESK-N16R2/`, not a
  one-off bug fix — see the status note below.

### Remaining known gap — diagnostic-only, does not block cutover
QACode_27's wake-tap-specific latency probe (Nexus b978dcc8 round 2 —
`recordWake()`, `lastWakeDetectedMs`) is still not ported here. That round
2 addition measures the `SleepManager` wake tap specifically (a touch
`console_main.cpp`'s read callback swallows before it ever reaches
`CardApp`/`TouchLog::recordDown()`), which is a separate hook into the
sleep/wake path, not part of the `downToDrawMs` probe above. Jared's
2026-12-06 b978dcc8 DoD only asked for the `downToDrawMs` probe (now
ported above); the wake-tap-specific round-2 probe stays deferred as a
follow-up unless a future ticket asks for it. `/touch-log` works and now
reports `downToDrawMs`; it just won't report `lastWakeDetectedMs` until
round 2 is ported too.

---

## [2.6.3] — 2026-12-30 (test build, NOT published)

- Space between a count and its word unit ("12,345,678 tok") on tiles and detail page; "F", "%" and sensor text unchanged (Nexus 7570e7e5).

Version bump only, so a spare CC13 can be told apart from 2.6.1 while the comma
change (Nexus 7570e7e5, listed under Unreleased above) is checked on hardware.
No tag, no S3 publish. The version may be renumbered when the change is released.

---

## [2.6.1] — 2026-12-11

### Changed (Nexus d2f116ae)
- Version bump only. The code is identical to 2.6.0. This release is the test
  vehicle for the night-window auto-install (`maybeAutoInstall()` in
  `src/Console/OtaWorker.cpp`). A console on 2.6.0 should install it
  unattended inside its night window, with no tap and no host `/ota-update`.

## [2.6.0] — 2026-12-10

### Fixed (Nexus 5dfe58df follow-up — Kevin 12-10 live-use report)
- **Night schedule now wins at night regardless of mode.** Kevin: "if I
  turn off screen saver it works.. but works too well.. it stays on
  through the Night also.. I want it to always go to sleep at the night
  time setting.. and actually turn on at end.." Root cause: the night
  window only ever applied in `Mode::Schedule`, and `setMode()` cleared
  the night-enabled flag outright the instant a different mode (e.g.
  AlwaysOn, "screensaver off") was picked — so turning off the daytime
  idle timeout silently turned off the whole night schedule too.
  `SleepManager`'s decision logic moved into a new, Arduino-free
  `Console/SleepScheduleCore` (unit tested — `test/sleep_schedule_core_test.cpp`,
  covers midnight-crossing windows, mode-independence of the night
  override, a reboot landing inside the night window, and night-end
  auto-wake with no tap); the night window is now active whenever
  `nightStartHour != nightEndHour`, independent of `mode()`, and
  `setMode()` no longer touches night settings at all. A tap at night
  still only wakes it for `idleTimeoutMinutes()` before it goes dark
  again, now in every mode, not just Schedule. Self-heals via this OTA
  alone — Kevin's console already has its night hours (22:00-07:00)
  persisted; only the mode-coupling that was ignoring them is gone.
- On-badge Settings: the SLEEP TIMEOUT and NIGHT SCHEDULE sections are no
  longer hidden based on the selected mode, since both now apply
  regardless of mode.

---

## [2.5.9] — 2026-12-06

### Fixed (Nexus b978dcc8 — DoD item 1)
- **`GET /touch-log` now reports `downToDrawMs`**, ported from QACode_27
  (`197cb9d`): `TouchLog::noteFirstDrawIfPending()` wired to a
  `DRAW_MAIN_END` LVGL event cb on the screen root in `console_main.cpp`'s
  `setup()`, armed by `recordDown()` and read back once the matching
  `recordOutcome()` lands. This is the touch-down-to-first-repaint number
  Nexus b978dcc8's DoD item 1 asked for, alongside the `LV_DEF_REFR_PERIOD`
  fix already shipped in `[2.5.8]` — both now in the release that publishes
  from this tag.

---

## [2.5.8] — 2026-12-05

### Fixed (Nexus 281ee5a2 — Gilfoyle hardware verify, 2026-12-05)
- **`/layout` 501'd on every OTA-only console.** The layout editor page
  was served only from the spiffs partition, written only by
  `pio run -e desk_console -t uploadfs` over USB. OTA writes app0/app1
  and never touches spiffs, so every console a buyer owns — none have a
  USB cable — got a permanent 501. Fixed by embedding
  `assets/layout_html.gz` straight into the app image
  (`board_build.embed_files`) so the page ships with the normal OTA
  push. `data/layout.html` + `uploadfs` remain as an optional USB
  override for dev boards.
- **The "+ Add" sheet never reached this repo's page.** `/tile-add`'s
  backend (`ActionClient::sendAdd`, `handleTileAddPost`) landed here in
  `e08db63`, but `data/layout.html` was still the pre-slice-4 copy —
  empty slots showed "coming in a later update" instead of opening the
  add sheet. Ported the current page from QACode_27 (stocks + world
  clock add types, the only two plugins this host build supports an add
  for today).

### Fixed (Nexus 281ee5a2 — before tag, Jared's GO addition, 2026-12-06)
- **Tap lag — `LV_DEF_REFR_PERIOD` 33ms → 16ms, ported from QACode_27
  (`197cb9d`, Nexus b978dcc8).** `[Unreleased]`'s known-gap note above had
  this backwards: it said only the diagnostic touch-latency probe was
  still missing, but the actual perf fix (this define) was unported too.
  Caught before tagging per Jared's GO on Nexus e566a1d5 — this repo
  would otherwise have shipped Kevin's console a visible tap-lag
  regression versus the QACode_27 line it OTA-replaces. The touch-log
  probe itself stays deferred (diagnostic-only, see above).

### Also included — rode along on `main` since this entry was drafted
- `f3da813` (Nexus 2829c150, PR #7) — wires `esp_core_dump` into
  `ResetLog` panic PC capture. Diagnostics-only, no behavior change for
  normal use; merged to `main` and CI/Codex-gate reviewed before this
  tag point but has no `BADGE_VERSION` bump or changelog entry of its
  own, so it is folded into this `2.5.8` tag rather than left
  undocumented. Flagging here instead of silently shipping it unlisted.

---

## [2.5.7] — 2026-12-04

### Added (Nexus 10f4e073 — single-source-of-truth cutover)
- **Screen mode picker — Always on / Timeout / Schedule (Nexus 5dfe58df,
  PR #4's `ce501005`+`57424459`), already native to this repo** (PR #4
  merged here 2026-12-02, before the anti-rollback gap made this repo
  unable to ship it) — this release is what finally carries it to the
  live console.
- **Night-mode OTA auto-install + `OtaWorker` concurrency guard**,
  ported in the `[2.5.5]` entry below — carried into this release.
- **`ActionClient::sendAdd()` + `POST /tile-add`, ported from QACode_27
  (Nexus 281ee5a2 slice 4).** The layout editor's "+ Add" button on an
  empty tile slot relays to whichever host last pushed cards, same
  dumb-relay shape as the existing `/tile-edit`/`/tile-move`. This
  repo's `handleLayoutGet()` already served the browser-side "+ Add" UI
  (byte-identical to QACode_27's) — only the backend handler was
  missing, so the button 404'd here until now.
- **Boot splash restored to Kevin's approved ASCII-art design (Nexus
  b6278d97), via `include/Console/BootSplash.h` ported from QACode_27.**
  This repo's own splash was still the superseded `f43f153a` block-glyph
  design and never got Kevin's "2!! that is it, perfect" revision or the
  typewriter boot-log add-on — shipping it as-is would have been a
  visible regression on a screen Kevin specifically signed off on days
  ago. `console_main.cpp`'s `ResetLog::markBootPhase()` panic-diagnostic
  checkpoints (Nexus b6e31c9b round 3, this repo's own addition that
  QACode_27 never got) are kept alongside the restored splash calls —
  this was a genuine two-way merge, not a one-directional copy.
- `BADGE_VERSION` 2.5.5 → 2.5.7, matching the live console's current
  release line.

### Resolved — the "Known gap" note above
Of the six files flagged 2026-12-03 as two-way-drifted
(`FeedClient.cpp`, `UsageServer.cpp`, `TouchLog.cpp`, `ActionClient.cpp`,
`HomeAssistantClient.cpp`, `WiFiProvisioning.cpp`) plus `console_main.cpp`
(found during this round, missed by the original file list): `FeedClient.cpp`
and `HomeAssistantClient.cpp` needed nothing, this repo was already ahead
(`ResetLog::ActionScope` tagging). `ActionClient.cpp`/`UsageServer.cpp`
needed `sendAdd()`/`/tile-add` (above). `WiFiProvisioning.cpp` and
`console_main.cpp` needed the boot-splash wiring (above). Only
`TouchLog.cpp`'s wake-tap diagnostic remains — see the note above this
entry.

**This repo is now the release path.** Tag this commit, publish to
`s3://bpotaupdates/DESK-N16R2/`, and retire `QACode_27`'s `env:desk_console`
— it stays in that repo's history as a reference/rollback copy, but no
future desk-console release is built from it. See QACode_27's own
CHANGELOG for the matching retirement note.

---

## [2.5.5] — 2026-12-04

### Added (Nexus 10f4e073 — single-source-of-truth investigation, continued)
- **Night-mode OTA auto-install, ported from QACode_27 (`fc1e8f9`/PR #58,
  Nexus d2f116ae).** `OtaWorker`'s background task now installs an
  available update unattended when `SleepManager::inNightWindow()` is true
  AND `SleepManager::isBacklightOff()` — the backlight-off check is what
  guarantees this never fires while the screen is awake from a tap, since
  a tap always clears it back to Awake first. Same signed
  verify-then-`Update.end()` path the on-device tap and `/ota-update`
  already use. `/ota-status` gains `autoInstall` (night schedule on/off)
  and `nextWindow` (e.g. `"23:00-07:00"`, or `null`). `SleepManager`'s
  previously-internal night-window check is now also exported as
  `inNightWindow()` (internal implementation renamed `inNightWindowImpl()`
  to make room), matching the equivalent split already live in QACode_27.
- **`OtaWorker` concurrency guard + LVGL gate during a flash, ported from
  QACode_27 (`877bee2`, Codex P1/P2 review on PR #58).** The unattended
  night-window install, `/ota-update`, and the on-device tap all call
  `OTA::installUpdate()`; it now refuses a concurrent call
  (`OTA::installInProgress()`) instead of racing the shared `Update`
  object and `ota.cpp`'s static download/scanner buffers. `console_main.cpp`'s
  `loop()` also skips `lv_timer_handler()`/`AppManager::tick()` for the
  duration of any install, so a tap waking the screen mid-download can't
  repaint over `installUpdate()`'s raw-TFT progress screen.

This closes two of the "Known gap" items from the `[Unreleased]` entry
above (night-mode auto-install, `OtaWorker` concurrency guard) but NOT
the rest — see that entry's updated list. Still not the release path.

---

## [2.5.4] — 2026-12-03

**Not yet tagged/published — see the note below.** `BADGE_VERSION` was
`2.5.1` on `main` (PR #2's bump) while `2.5.2`/`2.5.3` were ad hoc,
never-committed bumps applied only at local build/stage time for live
testing on Kevin's console (Nexus b6e31c9b's own bulletin trail) — this
commit jumps `main` straight to `2.5.4` to stay ahead of what is actually
live rather than re-using a number the OTA manifest's packed-integer
version check would treat as a downgrade.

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

### Fixed, fifth pass — a concrete suspect for the heap drop itself
`resolveWeatherStation()` (`FeedClient.cpp`, new in the 2.5.x weather
feature — the feature that lines up with this ticket's "min-free heap
has been ~41-42KB since 2.4.9's ~110KB" observation) opens TWO
`WiFiClientSecure`/`HTTPClient` pairs in the same function body: `client`/
`http` for the `points` lookup, then `client2`/`http2` for the
`observationStations` lookup. Its own comment claimed these are "two
sequential TLS sessions... never open at once," but that was never
actually true: `HTTPClient::_reuse` defaults to `true`
(`HTTPClient.h:280`), so `http.end()`'s `disconnect(false)` takes the
"tcp keep open for reuse" branch and skips `_client->stop()` entirely
(`HTTPClient.cpp:392-396`) — `client`'s mbedTLS session (RX+TX record
buffers, `ssl_client.cpp`'s `stop_ssl_socket()` never runs) stays fully
allocated for the rest of the function, exactly while `client2` opens a
*second*, concurrent TLS session for the stations lookup. Nothing in
this function ever actually reuses either connection (both `client`/
`http` and `client2`/`http2` are discarded at function return), so the
"kept open" session was pure waste, held alive by nothing but C++ scope
— and `resolveWeatherStation()` runs once per boot/reconfigure (its
result is cached into `weatherCfg.stationId`), which matches `ESP.
getMinFreeHeap()`'s behavior as a one-time, permanent low-water mark
rather than a progressive leak: the drop is the same size regardless of
whether uptime is 53s or 24000s+.

Added `http.setReuse(false)` / `http2.setReuse(false)` right after each
`begin()` so `end()` unconditionally calls `stop()` and the first
session's buffers are actually freed before the second opens — making
the existing "one TLS session at a time" comment true instead of
aspirational. Also added the same call to `fetchWeather()`/`fetchStock()`/
`fetchSport()` for consistency/defense-in-depth: those each only ever
hold one client, so there's no concurrent-doubling bug there today, but
leaving `_reuse` at its default there too meant each connection sat in
"kept open for reuse, never actually reused" limbo until its enclosing
function returned, for no benefit.

This is a real, verified-against-the-vendored-library-source bug and a
plausible contributor to the ticket's heap-floor regression, not a
simulated or hand-waved one — but it is NOT confirmed to be the actual
panic's trigger. It explains why the floor moved, which plausibly
explains why a previously-survivable allocation (Kevin's original 06:20
CT Settings-tap panic) tipped over, but confirming that chain needs the
real backtrace/heap/action-tag data this ticket's earlier passes
instrumented for, captured on a live device running this fix, on the
*next* abnormal reset — same caveat every pass before this one has
carried. `pio run -e desk_console` clean, same RAM/Flash as before
(42.8%/26.8%).

### Fixed, sixth pass — `otaBootLoopGuardTripped()`'s own streak counter had the same bug (Nexus 51747f1a)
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
