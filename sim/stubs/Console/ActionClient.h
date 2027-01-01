#pragma once
// Host-sim stand-in for include/Console/ActionClient.h (Nexus 365ba2c6).
// The real header pulls in <IPAddress.h> for recordHost(), which CardApp.cpp
// never calls. hasHost() is the only one CardApp.cpp still calls directly
// (buildDetail()'s initial status text) since Nexus de310768 moved the
// actual sendAction() call into ActionWorker.cpp — kept here anyway so a
// future direct call still links without touching this stub again. See
// sim/README.md.
namespace ActionClient {
inline bool hasHost() { return true; }
inline bool sendAction(const char* /*cardId*/) { return true; }
} // namespace ActionClient
