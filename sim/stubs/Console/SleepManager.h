#pragma once
#include "ArduinoCompat.h"

// Host-sim stand-in for include/Console/SleepManager.h (Nexus 5532d64a).
// The real module drives LEDC PWM and NVS, neither of which this native
// render-only harness has an equivalent for (see sim/README.md) — and
// touch/sleep/wake isn't simulated here at all (sim_main.cpp screenshots a
// fixed scenario, it never calls noteActivity()/tick()). This stub keeps
// only the getters/setters CardApp.cpp's Sleep & Display screen actually
// calls, fixed at the ticket's documented defaults, so that screen renders
// deterministically.
namespace SleepManager {

enum class Mode : uint8_t { AlwaysOn = 0, Timeout = 1, Schedule = 2 };

inline Mode currentSimMode = Mode::Timeout;
inline void setMode(Mode m) { currentSimMode = m; }
inline Mode mode() { return currentSimMode; }

inline uint8_t brightnessPercent() { return 100; }
inline void setBrightnessPercent(uint8_t, bool = true) {}

inline uint8_t idleTimeoutMinutes() { return 15; }
inline void setIdleTimeoutMinutes(uint8_t) {}

inline bool nightScheduleEnabled() { return false; }
inline uint8_t nightScheduleStartHour() { return 23; }
inline uint8_t nightScheduleEndHour() { return 7; }
inline void setNightSchedule(bool, uint8_t, uint8_t) {}

inline bool inNightWindow() { return false; }

} // namespace SleepManager
