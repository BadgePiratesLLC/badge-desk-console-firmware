#pragma once
#include <stdint.h>

// Pure, Arduino-free core of the desk console's screen-sleep decision logic
// (Nexus 5dfe58df; follow-up Nexus 5dfe58df, Kevin 12-10: "I want it to
// always go to sleep at the night time setting.. and actually turn on at
// end.."). Split out of SleepManager.cpp so the schedule math — midnight-
// crossing windows, reboot-during-night, night-end auto-wake — can be unit
// tested with a plain g++ build instead of needing the ESP32 toolchain.
// SleepManager.cpp owns every real side effect (Backlight_Module, NVS,
// millis(), ConsoleClock); this file only computes what SHOULD happen given
// inputs it's handed, and never reaches out to touch hardware itself.
//
// Nexus 5dfe58df follow-up fixes the actual bug: the night window used to
// only apply in Mode::Schedule, and switching to Mode::AlwaysOn used to
// clear the night-enabled flag outright (SleepManager::setMode() no longer
// does either). Night now wins at night regardless of mode, as long as a
// real (non-degenerate) window is configured — see inNightWindow().
namespace SleepScheduleCore {

enum class Mode : uint8_t { AlwaysOn = 0, Timeout = 1, Schedule = 2 };
enum class BacklightState : uint8_t { Awake = 0, Dimmed = 1, Off = 2 };

// What tick()/noteActivity() decided the backlight should do this call —
// SleepManager.cpp maps each to the matching Backlight_Module::setPercent()
// call. None means "leave it exactly as it is."
enum class Action : uint8_t { None, EnterDim, EnterOff, WakeToAwake };

// Everything that affects the decision but isn't runtime state: the
// persisted settings SleepManager.cpp loads from / writes to NVS.
struct Settings {
    Mode mode = Mode::Timeout;
    uint8_t idleTimeoutMin = 15;
    uint8_t nightStartH = 22; // Nexus 5dfe58df default: day 07:00-22:00
    uint8_t nightEndH = 7;
};

// Mutable state that persists across tick() calls. SleepManager.cpp keeps
// exactly one instance (its former file-scope statics, moved here 1:1) and
// passes it to every call by reference.
struct RuntimeState {
    BacklightState state = BacklightState::Awake;
    uint32_t lastActivityMs = 0;
    uint32_t dimStartedMs = 0;
    // 0 = no active night override; otherwise the millis() deadline a
    // night-window wake (triggered by a tap) stays awake until, regardless
    // of further activity.
    uint32_t nightOverrideUntilMs = 0;
    // True iff the current Dimmed/Off state was entered because of the
    // night schedule rather than the idle timeout. Lets tick() tell the two
    // apart so a night-induced sleep can clear itself the instant the
    // window ends, without waiting for a tap — an idle-timeout sleep never
    // does that.
    bool offDueToNight = false;
};

// True iff `hour` (0-23, already local-time- and DST-adjusted — that's
// ConsoleClock's job, not this function's) falls inside the night window.
// False if the window is degenerate (start == end, "no schedule
// configured") or the clock hasn't synced yet (`clockSynced` false) — never
// force the screen off on a bogus pre-epoch "midnight". Deliberately takes
// no `Mode` — this is the one piece of 5dfe58df's follow-up fix: night no
// longer depends on which of the three modes is selected.
bool inNightWindow(const Settings& cfg, int hour, bool clockSynced);

// Advances the state machine by one tick. `now` is millis(); `hour`/
// `clockSynced` come from ConsoleClock::currentHour24(). Mutates `rt` in
// place and returns the backlight action to perform, if any.
Action tick(const Settings& cfg, RuntimeState& rt, uint32_t now, int hour,
            bool clockSynced, uint32_t dimDurationMs);

// A real, forwarded tap. Mutates `rt`; returns true if this call just woke
// the screen from Dimmed/Off (so the caller knows to restore brightness).
bool noteActivity(const Settings& cfg, RuntimeState& rt, uint32_t now,
                   int hour, bool clockSynced, uint32_t nightWakeMs);

} // namespace SleepScheduleCore
