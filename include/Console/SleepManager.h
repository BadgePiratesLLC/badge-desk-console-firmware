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

// Nexus 5dfe58df: Kevin wants three mutually exclusive screen behaviors,
// not two independently-toggleable settings — "always on" has to mean
// always on, not "timeout happens to be set to Never and night schedule
// happens to be off." Schedule mode in particular behaves as AlwaysOn
// during the day (never idles out) and only applies a timeout to the
// post-tap wake window at night — see tick()'s mode dispatch.
enum class Mode : uint8_t { AlwaysOn = 0, Timeout = 1, Schedule = 2 };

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
// this is how long with no tap before the screen goes dark; in
// Mode::Schedule it's how long a night-time wake tap keeps the screen lit
// before it goes dark again. Ignored entirely in Mode::AlwaysOn.
void setIdleTimeoutMinutes(uint8_t minutes);
uint8_t idleTimeoutMinutes();

// 1-100. Values below 1 clamp to 1 — brightness 0 is what sleeping is for.
void setBrightnessPercent(uint8_t percent, bool persist = true);
uint8_t brightnessPercent();

// The day/night window for Mode::Schedule: "day" is [endHour24, startHour24)
// i.e. everything outside the night span below, and behaves exactly like
// Mode::AlwaysOn. "Night" is [startHour24, endHour24) (wraps midnight if
// start > end, e.g. 22 -> 7) — screen off regardless of activity, with a
// tap waking it for idleTimeoutMinutes() before it goes dark again.
// `enabled` is kept for back-compat with the /sleep-config JSON shape but
// no longer gates behavior on its own — only mode() == Schedule does.
void setNightSchedule(bool enabled, uint8_t startHour24, uint8_t endHour24);
bool nightScheduleEnabled();
uint8_t nightScheduleStartHour();
uint8_t nightScheduleEndHour();

// True right now, by wall clock, iff mode() == Schedule and the synced
// local hour falls inside [startHour24, endHour24) (wrapping midnight).
// Independent of backlight state — a tap can hold the screen briefly
// awake (see noteActivity()'s night-override) while this still reports
// true. False if mode() != Schedule or the clock hasn't synced yet
// (Nexus d2f116ae: OtaWorker's unattended-install gate needs this signal
// rather than reaching into isBacklightOff() alone, since a manual
// nighttime tap must not look like "still in the window, go ahead and
// flash").
bool inNightWindow();

} // namespace SleepManager
