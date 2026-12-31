#pragma once
#include "Console/CardStore.h"

// Nexus de310768: the LVGL/UI task must never wait on a network round trip.
// Before this existed, a Button-card tap ran ActionClient::sendAction() or
// HomeAssistantClient::handleTap() directly on the UI task — each one a
// blocking WiFiClient/HTTPClient call with its own multi-second connect +
// response timeout, chained (handleTap() does a service call THEN a
// re-fetch) so a single tap against an unreachable host/HA could freeze the
// whole badge for several seconds, during which no touch, redraw, or even
// the NEXT tap could be processed at all. Kevin's report ("lag... takes a
// few seconds or longer for me to click the button again") was that freeze,
// not a debounce.
//
// This module owns a dedicated FreeRTOS task plus two queues so the UI side
// of a tap is just "enqueue and return": CardApp paints pressed/pending
// feedback immediately, submit() never blocks, and the eventual ok/fail
// result shows up later via poll() on a future onTick(). The same task also
// drives HomeAssistantClient::loop() (see .cpp) — its periodic
// re-snapshot of every watched entity is the same shape of blocking HTTP
// call this ticket exists to fix, just automatic instead of tap-triggered,
// and keeping it on this one task (rather than giving HomeAssistantClient a
// second task of its own) keeps every HA-sourced CardStore::upsert() call
// confined to a single non-UI task instead of two. FeedClient::loop()
// (Nexus 06dd5936 STEP 2 item 2, keyless weather/stocks/sports) rides the
// same pump for the same reason — one more blocking-HTTP-call source, one
// task, not a third.
namespace ActionWorker {

struct Result {
    char cardId[CardStore::Card::ID_LEN] = "";
    bool ok = false;
    // What actually got called ("ha-direct:<entity_id>" or
    // "host-action:<card_id>") — the serial trace this ticket's proof
    // requires, and what GET /action-status reports so Jared can read it
    // without a serial monitor attached (same gap Nexus ba0be49a closed on
    // the attempt side; this closes it on the result side too).
    char target[80] = "";
};

// Creates the request/result queues and starts the worker task. Call once
// during setup(), after HomeAssistantClient::begin() (the worker calls its
// loop()) and after UsageServer::begin() (registers GET /action-status on
// the shared listener).
void begin();

// UI-task only. Never blocks: returns false only if the request queue is
// already full (worker is more than a few taps behind), in which case the
// caller should show failure feedback immediately rather than silently
// drop the tap.
bool submit(const char* cardId);

// UI-task only. Same contract as submit(), for a TV Room remote button
// (Nexus 3844dcbc). `action` is a RoomRemoteLink::Action. The result comes back
// through poll() with cardId "rr:<action>".
bool submitRemote(uint8_t action);

// UI-task only. Never blocks: pops at most one finished result per call.
// Call in a drain loop from CardApp::onTick() every tick.
bool poll(Result& out);

} // namespace ActionWorker
