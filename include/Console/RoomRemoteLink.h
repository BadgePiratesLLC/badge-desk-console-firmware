#pragma once
#include <stdint.h>
#include <stddef.h>
#include "Console/RoomRemoteCore.h"

// TV Room remote <-> Home Assistant (Nexus 3844dcbc).
//
// Works with no computer: it only uses the console's own link to Home
// Assistant over Wi-Fi (HomeAssistantClient). Nothing here talks to the host
// app, so the status can never be "Waiting" for a PC (Jared 2026-12-30).
//
// Threading, same rule as the rest of the console: everything that does
// network I/O (loop(), perform()) runs on ActionWorker's task only; the UI
// task only calls snapshot() and positionNowS(), which copy cached state
// under a spinlock and never block.
namespace RoomRemoteLink {

enum class Action : uint8_t {
    PlayPause, Skip, VolUp, VolDown,
    Light0, Light1, Light2,
    Back10,        // method comes from RoomRemoteCore's proven table
    RefreshMedia,  // re-read the TV entity now (used to check a Back 10)
};

// Loads entity ids from NVS (namespace "rr_cfg"; defaults below), registers
// POST /rr-config and GET /rr-status on the shared listener, and registers
// the entities with HomeAssistantClient. After HomeAssistantClient::begin().
void begin();

// ActionWorker's task only. Reads the TV and the three lights once HA is
// connected, then every ~25 s, so an unchanged state never goes stale.
void loop();

// ActionWorker's task only. Blocks up to a couple of seconds on HA.
// Returns true only if HA accepted the call. Back 10 on an app with no
// proven method sends nothing and returns false.
bool perform(Action a);

// UI task. Fills link/play/app/title/lights/tvStateKnown in `m`; leaves
// clock, date, weather, night, back10, pressed and waiting flags alone.
void snapshot(RoomRemoteCore::RemoteModel& m);

// UI task. Where the TV says playback is now, in seconds, extrapolated while
// playing; -1 when the app reports no position.
int positionNowS();

// Factory reset: forgets the stored entity ids.
void clearPersisted();

} // namespace RoomRemoteLink
