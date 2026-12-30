#pragma once
// Host-sim stand-in for include/Console/FeedClient.h (Nexus 06dd5936 STEP 2
// item 2). The real module owns TLS HTTPClient fetches against live
// internet feeds — nothing this native render harness can or needs to do.
// CardApp.cpp only ever calls clearPersisted() (factory reset, Nexus
// 4c522109); no NVS to clear here. See sim/README.md.
namespace FeedClient {
inline void clearPersisted() {}
} // namespace FeedClient
