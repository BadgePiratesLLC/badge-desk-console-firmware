#pragma once
// Host-sim stand-in for include/Console/HomeAssistantClient.h (Nexus
// 06dd5936 STEP 2). The real module owns a persistent WebSocket client —
// nothing this native build can or needs to link. CardApp.cpp only ever
// reads configured()/connected() directly now (buildSettings()'s
// Connection row, Nexus b72414ab) — isManagedEntity()/handleTap() moved
// into ActionWorker.cpp's routing (Nexus de310768) and are kept here only
// so a future direct call still links. Always "not configured" here —
// never calling into a real HA link is correct for a render-only harness.
// See sim/README.md.
namespace HomeAssistantClient {
inline bool configured() { return false; }
inline bool connected() { return false; }
inline bool isManagedEntity(const char* /*entityId*/) { return false; }
inline bool handleTap(const char* /*entityId*/) { return false; }
// Nexus 4c522109: CardApp.cpp's factory-reset handler calls this; no NVS
// to clear on this render-only harness.
inline void clearPersisted() {}
} // namespace HomeAssistantClient
