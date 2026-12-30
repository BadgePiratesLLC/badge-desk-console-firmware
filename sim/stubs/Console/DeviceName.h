#pragma once
// Host-sim stand-in for include/Console/DeviceName.h (Nexus 4c522109).
// The real module persists to NVS (Preferences.h, ESP-only). CardApp.cpp's
// Settings/rename UI only ever reads get()/MAX_LEN and calls
// setAndPersist() — this keeps an in-memory name so the rename flow is
// visually testable in the sim without any NVS stand-in. See sim/README.md.
#include "ArduinoCompat.h"

namespace DeviceName {
static constexpr uint8_t MAX_LEN = 32;

inline String& simStored() { static String v = "Desk Console SIM1"; return v; }

inline const String& get() { return simStored(); }

inline bool setAndPersist(const String& name) {
    String clean = name;
    while (!clean.empty() && clean.front() == ' ') clean.erase(clean.begin());
    while (!clean.empty() && clean.back() == ' ') clean.pop_back();
    if (clean.empty() || clean.size() > MAX_LEN) return false;
    simStored() = clean;
    return true;
}

inline void clearPersisted() { simStored() = "Desk Console SIM1"; }
} // namespace DeviceName
