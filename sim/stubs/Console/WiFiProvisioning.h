#pragma once
// Host-sim stand-in for include/Console/WiFiProvisioning.h (Nexus
// 4c522109). CardApp.cpp's "Set up Wi-Fi again" button only ever calls
// reopenSetupPortal() and clearPersisted(); the real module blocks forever
// serving a captive portal and touches NVS, neither of which this host
// render harness can or needs to do. See sim/README.md.
#include "ArduinoCompat.h"

namespace WiFiProvisioning {
inline void reopenSetupPortal() {}
inline void clearPersisted() {}
} // namespace WiFiProvisioning
