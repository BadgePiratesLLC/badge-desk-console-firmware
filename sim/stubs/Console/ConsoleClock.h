#pragma once
#include <cstdio>
// Host-sim stand-in for include/Console/ConsoleClock.h (Nexus 7175f3fc).
// The real module reads the ESP32's SNTP-synced system clock, which this
// native build has no equivalent for — and a screenshot that changed every
// time it was regenerated would defeat the point of comparing it against
// an approved mockup. Always reports a fixed, already-synced time so the
// header's layout is exercised deterministically.
namespace ConsoleClock {
inline void begin(const char* = "pool.ntp.org") {}
inline bool formatTime(char* buf, size_t len) {
    snprintf(buf, (int)len, "8:20 AM");
    return true;
}
} // namespace ConsoleClock
