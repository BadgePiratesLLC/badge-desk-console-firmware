#pragma once
// Host-sim stand-in for the handful of Arduino-framework globals CardApp.cpp
// pulls in transitively (Console/AuthToken.h, QA/Menu.h -> Includes.h on real
// firmware). Only what CardApp.cpp's translation unit actually references —
// this is not a general Arduino shim, see sim/README.md.
#include <chrono>
#include <cstdint>
#include <string>

using String = std::string;

inline uint32_t millis() {
    using namespace std::chrono;
    static const auto t0 = steady_clock::now();
    return (uint32_t)duration_cast<milliseconds>(steady_clock::now() - t0).count();
}

// Nexus 4c522109: CardApp.cpp's factory-reset confirm calls delay()/
// ESP.restart() the same way the firmware does before actually rebooting
// — both no-ops here, a render harness has no device to reboot.
inline void delay(uint32_t) {}

struct SimEspClass {
    inline void restart() {}
};
inline SimEspClass ESP;
