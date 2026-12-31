#pragma once
#include <stdint.h>
#include <stddef.h>
#include "Console/CardStore.h"
#include <ArduinoJson.h>

// Badge-to-Home-Assistant direct link (Nexus 06dd5936 STEP 2 item 1, Jared's
// 14:59 ruling: "HA direct. This is what Kevin will actually use in the TV
// room... Order: 1. HA direct.").
//
// Unlike UsageServer/ActionClient (the host-mediated path, where the badge
// holds no provider credentials and only ever tells a host "this got
// tapped"), this module *does* hold a credential: HA's long-lived access
// token, because the whole point of the standalone rescope is that there is
// no host guaranteed to be running. The badge talks to HA itself:
//   - ws://<host>:<port>/api/websocket — auth once, subscribe_events
//     state_changed, one persistent connection, reconnect/backoff on drop.
//   - plain ws:// per Jared's ruling: HA is LAN-local, so paying mbedTLS's
//     ~35-50KB/session RAM cost here would be strictly worse than the (a)
//     keyless feeds, which at least have no LAN-local alternative.
//     setInsecure()/TLS is for the public internet feeds ONLY — never for
//     HA, OTA, or anything else carrying a credential (Jared's ruling).
//   - entities the badge is told to watch become CardStore::upsert() calls
//     made by this module directly — same struct, same ttlSeconds/
//     isExpired() staleness math, same CardApp renderer. No second
//     rendering path, no new UI code.
//   - a watched entity that's also a Button-type card routes its tap here
//     (see handleTap()) instead of ActionClient, with a REST
//     POST /api/services/<domain>/<service> call carrying the token.
//
// Interim config entry point: until the on-badge config page (item 3)
// exists, POST /ha-config (see .cpp) on UsageServer's shared listener is
// the only way to give a badge its HA host/token/watch-list. It is
// deliberately shaped like the eventual config page's payload so item 3
// can just replace "curl this" with "a form that POSTs this" — see
// HaConfig below.
//
// GET /ha-status (same shared token) is the read/verification path
// Gilfoyle's 07bf457 review asked for: {configured, connected,
// entities:[{id,title,value,state,receivedAgoMs}]} — reports what
// CardStore actually holds, not this module's own idea of state.
namespace HomeAssistantClient {

// One entity the badge renders as a card and (optionally) can tap.
// MAX_ENTITIES is capped at CardStore::MAX_CARDS: watching more than the
// badge can ever show at once has no effect, so the config route rejects
// it outright rather than silently truncating.
struct WatchedEntity {
    // Same width as CardStore::Card::ID_LEN (bumped to 40 alongside this
    // module, see CardStore.h) — an HA-direct card's id IS its entity_id,
    // so one constant, not two independently-chosen buffer sizes.
    static constexpr uint8_t ID_LEN = CardStore::Card::ID_LEN;
    static constexpr uint8_t TITLE_LEN = CardStore::Card::TITLE_LEN;

    char entityId[ID_LEN] = "";
    char title[TITLE_LEN] = "";
    CardStore::CardIcon icon = CardStore::CardIcon::None;
    // Nexus 3d4086d4 item 6: display order among this badge's own HA-direct
    // cards, mirrored onto CardStore::Card::order so CardApp's existing
    // sort-by-order render picks it up with no renderer changes. Settable
    // only via POST /ha-config/remove's sibling, POST /ha-config/reorder
    // (see .cpp) — a full /ha-config POST still assigns order = position in
    // that POST's own entity list, same as it always implicitly did.
    int16_t order = 0;
};

constexpr size_t MAX_ENTITIES = CardStore::MAX_CARDS;

// Loads any persisted HA config (host/port/token/watch-list) from NVS,
// registers POST /ha-config on UsageServer::httpServer(), and — if a host
// and token are already configured — starts the connect/backoff state
// machine. Call once during setup(), after UsageServer::begin() (the route
// needs the shared server to already exist) and after CardStore::begin().
void begin();

// Drives the WebSocket client: processes incoming frames, advances the
// reconnect/backoff state machine, and re-snapshots all watched entities
// periodically while connected (so an unchanging entity's card doesn't
// drift toward "stale" purely from CardStore's ttlSeconds clock while the
// HA link is actually healthy).
//
// Nexus de310768: the periodic re-snapshot is a blocking HTTPClient GET
// per watched entity (fetchEntityState(), up to MAX_ENTITIES=12 of them).
// Nexus ae06dfe9 (Codex PR #13 P1): one entity now advances per loop()
// call instead of all of them back to back, so this still can't freeze
// the badge for a whole multi-entity pass. Call this ONLY from
// ActionWorker's dedicated task (see ActionWorker.cpp) — never from the UI
// task — or a slow/unreachable HA instance freezes the whole badge on a
// timer, not just on a tap.
void loop();

// Applies at most one queued /ha-config POST (see handleHaConfigPost() in
// the .cpp). Nexus ae06dfe9 (Codex PR #18 P1): config changes used to
// mutate haHost/haToken/entities directly from the UI/HTTP task while this
// same state was read/written from ActionWorker's task via loop()/
// handleTap(). Call this ONLY from ActionWorker's task, right alongside
// loop(), so every writer of that state stays on one task.
void pumpConfigRequests();

// True once a host *and* token are both configured (NVS or this boot's
// /ha-config POST) — distinct from connected() below.
bool configured();

// True while the WebSocket auth handshake has completed and
// subscribe_events is live. False while disconnected or backing off; a
// caller doesn't need this to tell cards are stale (CardStore::isExpired()
// already does, once receivedAtMs stops advancing) but it's useful for a
// future connection-status tile, same role ConnectionStatus plays for the
// host-mediated path.
bool connected();

// True if entityId is in the configured watch-list — CardApp checks this
// before routing a Button-card tap to ActionClient (host-mediated) vs
// here (HA-direct). A card id and an HA entity_id are the same string for
// HA-sourced cards; there is no separate mapping table.
bool isManagedEntity(const char* entityId);

// Fires the default action for entityId's domain and blocks for the HTTP
// result (short timeout). domain.toggle for most domains that support it
// (via HA's generic homeassistant.toggle service — covers light/switch/
// fan/cover/input_boolean in one call shape); scene/script use turn_on,
// since neither has a toggle service. Returns false if not configured/
// connected or the entity isn't watched.
//
// Nexus de310768: this blocks, same as it always has — what changed is
// WHO calls it. Call this only from ActionWorker's task (see
// ActionWorker.cpp), never from the UI task directly.
bool handleTap(const char* entityId);

// ---- Room Remote hooks (Nexus 3844dcbc) ----------------------------------
// The TV Room remote (RoomRemoteLink) needs state and attributes from a few
// entities that are NOT in the Classic watch-list and must NOT become
// Classic tiles (a media_player, three lights). It rides this module's one
// WebSocket and one task instead of opening a second HA connection.

// Called on ActionWorker's task with a filtered {"state","attributes":{...}}
// object whenever a registered entity changes. Keys kept in attributes:
// friendly_name, app_name, app_id, media_title, media_position,
// media_position_updated_at, media_duration (everything else is dropped by
// the parse filter so a huge attribute blob cannot grow the DOM).
using ExtraStateFn = void (*)(const char* entityId, JsonObjectConst newState);

// Registers up to MAX_EXTRA entities and the callback. Safe from any task
// (copied under a spinlock); an empty list unregisters.
constexpr size_t MAX_EXTRA = 8;
void setExtraWatch(const char* const* entityIds, size_t count, ExtraStateFn fn);

// Blocking REST GET of /api/states/<id> with the same filter. ActionWorker's
// task only. Returns false when HA is not configured/connected or on error.
bool restGetState(const char* entityId, JsonDocument& out);

// Blocking REST POST /api/services/<domain>/<service> with a JSON body.
// ActionWorker's task only. jsonBody must carry its own entity_id.
bool postService(const char* domain, const char* service, const char* jsonBody);

// Wipes the persisted HA host/token/watch-list from NVS — Nexus 4c522109
// section C (factory reset). Without this, a reset badge still comes back
// up HA-configured: begin() reloads this module's "ha_cfg" namespace at
// boot independently of whatever Wi-Fi/pairing/cards factory reset wiped.
void clearPersisted();

} // namespace HomeAssistantClient
