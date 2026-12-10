#pragma once
#include <stdint.h>
#include "Console/SleepScheduleCore.h"

// Desk console sleep mode (Nexus 5532d64a — Kevin: "It should also have a
// sleep mode.. right.. that is settable.. screen goes dark.."). Idle
// timeout dims then turns the backlight fully off to cut heat/power when
// nobody's looking at the badge; a tap anywhere wakes it, and the FIRST
// tap only wakes — console_main.cpp's touch read callback swallows it
// before AppManager ever sees it, so waking the badge never also fires
// whatever tile happened to be underneath the finger.
//
// Wi-Fi/HA/feed traffic is on its own tasks (ActionWorker, HomeAssistantClient's
// WebSocket) and never touches this module — CardStore keeps getting
// updated while asleep, so the screen is already fresh the instant it
// wakes.
//
// Settings persist in NVS (Preferences, namespace "sleep"), same mechanism
// WiFiProvisioning/AuthToken/CardStore/HomeAssistantClient already use, so
// they survive reboot and OTA.
//
// The actual decision logic (state machine + night-window math) lives in
// the Arduino-free Console/SleepScheduleCore so it can be unit tested with
// a plain g++ build — see test/sleep_schedule_core_test.cpp. This module
// is the thin Arduino-facing wrapper: it owns NVS load/save, the
// ConsoleClock/Backlight_Module/millis() calls, and the HTTP config route.
namespace SleepManager {

// Nexus 5dfe58df: Kevin wants three selectable DAYTIME screen behaviors —
// "always on" has to mean no idle dimming, not "timeout happens to be set
// to Never." Nexus 5dfe58df follow-up (Kevin 12-10, "it stays on through
// the Night also.. I want it to always go to sleep at the night time
// setting"): the night window now wins over whichever of these three is
// selected — a mode no longer has any say over night behavior, only over
// what happens during the day. See SleepScheduleCore::tick()'s dispatch.
using Mode = SleepScheduleCore::Mode;

// Attaches backlight PWM on `blPin` (see Backlight_Module) and applies the
// persisted brightness. Call once from setup(), after the boot splash's
// own raw digitalWrite(TFT_BL, HIGH) — ownership of the pin passes to this
// module from that point on.
void begin(uint8_t blPin);

// Call every loop() iteration, unconditionally — this is what drives the
// dim -> off transition and the night-schedule check, so it must keep
// running even while isAsleep() is true (that's the only thing capable of
// ever clearing it again, short of a touch).
void tick();

// Any user activity (a real, forwarded tap). Resets the idle clock and,
// if the screen was dimmed or off, restores it to the awake brightness.
// Idempotent — safe to call on every ordinary tap whether or not the
// badge was asleep.
void noteActivity();

// True once the screen has started winding down (dimmed OR fully off).
// console_main.cpp's touch read callback checks this BEFORE calling
// noteActivity() to decide whether the current tap is a wake-only tap
// that must be swallowed rather than forwarded to AppManager.
bool isAsleep();

// True only once the backlight is fully off (not just dimmed) — the point
// at which console_main.cpp's loop() stops calling AppManager::tick(), so
// LVGL stops repainting/animating a screen nobody can see. Rendering
// resumes the instant noteActivity() wakes it back up.
bool isBacklightOff();

// --- Settings (each setter persists to NVS immediately) ---

// Which of the three behaviors is active. Switching modes does not clear
// the other modes' settings (timeout minutes, schedule hours) — they're
// remembered so flipping back to Timeout or Schedule restores what was
// there before, same as any other picker.
void setMode(Mode mode);
Mode mode();

// Snaps to the nearest of {0 (Never), 1, 5, 15, 30, 60}. In Mode::Timeout
// this is how long with no tap before the screen goes dark during the day;
// at night (any mode) it's how long a wake tap keeps the screen lit before
// it goes dark again. Ignored during the day in Mode::AlwaysOn/Schedule.
void setIdleTimeoutMinutes(uint8_t minutes);
uint8_t idleTimeoutMinutes();

// 1-100. Values below 1 clamp to 1 — brightness 0 is what sleeping is for.
void setBrightnessPercent(uint8_t percent, bool persist = true);
uint8_t brightnessPercent();

// The day/night window: "day" is [endHour24, startHour24), i.e. everything
// outside the night span below. "Night" is [startHour24, endHour24)
// (wraps midnight if start > end, e.g. 22 -> 7) — screen off regardless of
// activity or mode(), with a tap waking it for idleTimeoutMinutes() before
// it goes dark again. Nexus 5dfe58df follow-up (Kevin 12-10): `enabled`
// used to gate this via mode() == Schedule, and setMode() used to clear it
// the instant you picked a different mode — that coupling is exactly what
// let the screen stay lit all night once "screensaver" (Timeout) was
// turned off. Night enforcement is now unconditional: active whenever
// startHour24 != endHour24, independent of mode() and of `enabled`.
// `enabled` is kept only for the /sleep-config JSON shape's back-compat
// field name; it no longer gates anything here.
void setNightSchedule(bool enabled, uint8_t startHour24, uint8_t endHour24);
bool nightScheduleEnabled();
uint8_t nightScheduleStartHour();
uint8_t nightScheduleEndHour();

// True right now, by wall clock, iff startHour24 != endHour24 and the
// synced local hour falls inside [startHour24, endHour24) (wrapping
// midnight). Independent of mode() (Nexus 5dfe58df follow-up) and of
// backlight state — a tap can hold the screen briefly awake (see
// noteActivity()'s night-override) while this still reports true. False
// if the clock hasn't synced yet (Nexus d2f116ae: OtaWorker's
// unattended-install gate needs this signal rather than reaching into
// isBacklightOff() alone, since a manual nighttime tap must not look like
// "still in the window, go ahead and flash").
bool inNightWindow();

} // namespace SleepManager
