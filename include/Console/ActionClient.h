#pragma once
#include <stdint.h>
#include <IPAddress.h>

// The reverse channel for button-type cards (Nexus 7c9c1a15, HA-plugin
// scope addition 2026-11-21): the badge is still a dumb renderer and
// still holds no provider credentials of its own, but a *button* card
// needs some way to tell the host "this one got tapped" so the host can
// make the one real call (to Home Assistant or whatever) that actually
// does something.
//
// Rather than giving the badge a separate "host address" provisioning
// step, it just remembers whoever last successfully POSTed /cards: the
// host's own IP (read straight off the TCP connection UsageServer already
// has open) plus a port the host tells us about via the X-Action-Port
// header. Tapping a button card is then one outbound POST back to that
// same host/port, carrying the same shared AuthToken the host used to
// push cards here — one shared secret, used in both directions.
namespace ActionClient {

void recordHost(IPAddress ip, uint16_t actionPort);

// True once a host has successfully pushed at least one /cards POST
// with a usable X-Action-Port this boot — sending an action before that
// is pointless, there's nobody to send it to.
bool hasHost();

// Blocking POST (short timeout) of {"id": cardId} to the recorded host's
// /action endpoint, with the badge's own AuthToken. Returns true on a 2xx
// response. The host, not the badge, decides what cardId means — this
// function knows nothing about Home Assistant or any other feed.
bool sendAction(const char* cardId);

// Nexus 281ee5a2 slice 2 (layout editor, edit-in-place): relays an edit
// made on the badge-served /layout page (rename a tile's value, recolor
// it, or delete it) back to the same recorded host, the same way a
// button-card tap already does. bodyJson is sent verbatim as the POST
// /edit body (UsageServer.cpp's /tile-edit handler builds it from the
// browser's request). statusOut, if non-null, receives the raw HTTP
// status the host returned (0 if no host is recorded yet, or the
// connection/response never completed) so the browser can be told why an
// edit failed instead of just "false". Returns true only on a 2xx.
bool sendEdit(const char* bodyJson, int* statusOut);

// Nexus 281ee5a2 slice 3 (layout editor, drag/reorder): relays a reorder
// made on the badge-served /layout page back to the same recorded host,
// same shape as sendEdit() — bodyJson is sent verbatim as the POST /move
// body (UsageServer.cpp's /tile-move handler builds it from the browser's
// drag-and-drop result: the full `{"moves":[{"id","order"}, ...]}` set so
// the host can persist every affected card's position in one call instead
// of N round trips). statusOut semantics match sendEdit().
bool sendMove(const char* bodyJson, int* statusOut);

// Nexus 281ee5a2 slice 4 (layout editor, "+ Add"): relays a tap on an
// empty slot's "+ Add" button, same shape as sendEdit()/sendMove() —
// bodyJson is sent verbatim as the POST /add body (UsageServer.cpp's
// /tile-add handler builds it from the browser's chosen feed type plus
// whatever the buyer typed). statusOut semantics match sendEdit().
bool sendAdd(const char* bodyJson, int* statusOut);

} // namespace ActionClient
