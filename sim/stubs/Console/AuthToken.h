#pragma once
// Host-sim stand-in for include/Console/AuthToken.h (Nexus 365ba2c6).
//
// The real header pulls in <Arduino.h>/<WebServer.h> for requireValid() and
// exchangePairCode(), neither of which CardApp.cpp's Grid/Detail/Pairing UI
// code calls. This stub keeps only the subset CardApp.cpp actually uses, so
// CardApp.cpp itself compiles and links completely unmodified. See
// sim/README.md.
#include "ArduinoCompat.h"

namespace AuthToken {
// sim_main.cpp flips this before rendering the "just paired" scenario.
inline bool& simConsumedFlag() { static bool v = false; return v; }

inline String generatePairCode() { return "123456"; }
inline bool pairCodeActive() { return !simConsumedFlag(); }
inline uint32_t pairCodeMsRemaining() { return 4 * 60 * 1000 + 58 * 1000; }
inline const String& currentPairCode() { static String c = "123456"; return c; }
inline bool isLockedOut() { return false; }
inline uint32_t lockoutMsRemaining() { return 0; }
inline bool pairCodeConsumed() { return simConsumedFlag(); }
// Nexus 4c522109: CardApp.cpp's factory-reset confirm calls this — no-op
// here, there's no real NVS in this render harness to wipe.
inline void factoryReset() {}
} // namespace AuthToken
