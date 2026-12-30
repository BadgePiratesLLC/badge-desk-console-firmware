#pragma once
// Host-sim stand-in for include/Console/Mdns.h (Nexus 4c522109).
// CardApp.cpp's rename-save handler calls restart() after a successful
// on-device rename; the real module re-advertises over ESPmDNS, which this
// host render harness has no stand-in for and doesn't need. See
// sim/README.md.
namespace Mdns {
inline bool restart() { return true; }
} // namespace Mdns
