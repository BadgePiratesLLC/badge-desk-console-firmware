#pragma once
#include "Console/CardStore.h"

// Host-sim stand-in for include/Console/ActionWorker.h (Nexus de310768).
// The real module owns a FreeRTOS task + queues — nothing this native
// render-only harness can or needs to link. CardApp.cpp only ever calls
// submit() (always "accepted", never a real tap) and poll() (never a
// result — this harness doesn't simulate touch, see sim/README.md, so no
// tile ever actually reaches pending state to need one). begin() is unused
// here; CardApp.cpp never calls it.
namespace ActionWorker {

struct Result {
    char cardId[CardStore::Card::ID_LEN] = "";
    bool ok = false;
    char target[80] = "";
};

inline bool submit(const char* /*cardId*/) { return true; }
inline bool poll(Result& /*out*/) { return false; }

} // namespace ActionWorker
