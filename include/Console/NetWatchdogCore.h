#pragma once
// Pure timer logic for NetWatchdog layer 3 (Nexus 2a727fc5). Header-only so a
// host test can build it without the ESP toolchain.
//
// Bug it fixes: loop() read now = millis(), then the ping task stored
// lastGatewayOkMs = millis() one tick later. now - lastGatewayOkMs in uint32_t
// wrapped to 4294967295, so "gateway unreachable for 10 min" was true at once
// on a board that was serving no requests (spare CC13, 2026-12-31 09:16Z).
#include <stdint.h>
#include <stdio.h>

namespace NetWatchdogCore {

// Milliseconds from `stamp` to `now`. A stamp newer than now (another task
// stored it after now was read) counts as 0, not ~49 days. Also stays right
// across the 49-day millis() rollover because the difference is signed 32-bit.
inline uint32_t ageMs(uint32_t now, uint32_t stamp) {
    int32_t d = (int32_t)(now - stamp);
    return d < 0 ? 0u : (uint32_t)d;
}

// Gateway counts as unreachable only if the last reply is old AND at least one
// real ping timeout happened since that reply. "Ping could not be started" is
// not a timeout and never counts.
inline bool gatewayUnreachable(uint32_t now, uint32_t lastOkMs,
                               uint32_t timeoutsSinceOk, uint32_t thresholdMs) {
    return timeoutsSinceOk > 0 && ageMs(now, lastOkMs) > thresholdMs;
}

inline bool shouldRestart(uint32_t now, uint32_t lastRequestMs, uint32_t lastOkMs,
                          uint32_t timeoutsSinceOk, uint32_t thresholdMs) {
    return ageMs(now, lastRequestMs) > thresholdMs &&
           gatewayUnreachable(now, lastOkMs, timeoutsSinceOk, thresholdMs);
}

// Short cause text for the restart log entry (ResetLog entries are 160 chars
// including uptime and heap, so keep this under ~70).
inline void formatCause(char* out, size_t cap, uint32_t now, uint32_t lastRequestMs,
                        uint32_t lastOkMs, bool inFlight, int startErr, uint32_t timeouts) {
    snprintf(out, cap, "netwd-hang-10min gw=%lus req=%lus fl=%d err=%d to=%lu",
             (unsigned long)(ageMs(now, lastOkMs) / 1000UL),
             (unsigned long)(ageMs(now, lastRequestMs) / 1000UL),
             inFlight ? 1 : 0, startErr, (unsigned long)timeouts);
}

} // namespace NetWatchdogCore
