#pragma once
#include <stdint.h>

// Host-sim stand-in for include/Console/TouchLog.h (Nexus 83151cc1). The
// real module registers a WebServer route and keeps a ring buffer that's
// only ever useful against a real touch controller + HTTP listener,
// neither of which this native render harness has. CardApp.cpp's gate
// logic (classifyTouchForGate()) still needs the Outcome enum to exist and
// compare equal/not-equal the same way the real one does; the recording
// calls themselves are no-ops here. See sim/README.md.
namespace TouchLog {

enum class Outcome : uint8_t {
    Accepted,
    Edge,
    TooShort,
    Debounced,
    GestureSwipe,
};

inline void begin() {}
inline void recordDown(int16_t /*x*/, int16_t /*y*/) {}
inline void recordOutcome(int16_t /*upX*/, int16_t /*upY*/, int8_t /*tileSlot*/,
                           const char* /*cardId*/, Outcome /*outcome*/) {}
inline void noteActionTarget(const char* /*cardId*/, const char* /*target*/) {}

} // namespace TouchLog
