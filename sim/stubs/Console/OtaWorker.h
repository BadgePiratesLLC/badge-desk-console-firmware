#pragma once
#include "ArduinoCompat.h"

// Host-sim stand-in for include/Console/OtaWorker.h (Nexus ad98fbf6). The
// real module owns a FreeRTOS task — nothing this native render-only
// harness can or needs to link. Always reports "no update, nothing in
// flight" so the Settings/header-detail screenshots render the steady
// "Check for update" state; begin()/requestCheckNow() are unused here
// (this harness doesn't simulate touch, see sim/README.md).
namespace OtaWorker {

inline void begin() {}
inline bool requestCheckNow() { return true; }
inline bool checkInFlight() { return false; }
inline bool availableVersion(String& /*outVersion*/) { return false; }

} // namespace OtaWorker
