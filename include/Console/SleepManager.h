#pragma once
#include <stdint.h>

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
namespace SleepManager {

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

// Snaps to the nearest of {0 (Never), 1, 5, 15, 30, 60}.
void setIdleTimeoutMinutes(uint8_t minutes);
uint8_t idleTimeoutMinutes();

// 1-100. Values below 1 clamp to 1 — brightness 0 is what sleeping is for.
void setBrightnessPercent(uint8_t percent, bool persist = true);
uint8_t brightnessPercent();

// Screen off between startHour24 and endHour24 (wraps midnight if
// start > end, e.g. 23 -> 7) regardless of activity. A tap still wakes it,
// but only for 60s before it goes back to sleep on its own.
void setNightSchedule(bool enabled, uint8_t startHour24, uint8_t endHour24);
bool nightScheduleEnabled();
uint8_t nightScheduleStartHour();
uint8_t nightScheduleEndHour();

} // namespace SleepManager
