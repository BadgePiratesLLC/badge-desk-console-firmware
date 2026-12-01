#pragma once
#include <Arduino.h>
#include <IPAddress.h>

// Header connection indicator (Nexus 7175f3fc item 5): a small icon+word
// between the clock and Pair, telling the buyer at a glance whether the
// badge is paired and whether the host is actually talking to it right
// now — distinct from AuthToken's pairing mechanics, which this module
// reads but doesn't own.
namespace ConnectionStatus {

enum class State { NotPaired, Waiting, Reconnecting, Connected };

// Call from UsageServer's POST /cards handler right after a push passes
// auth and parses as a valid card array — regardless of how many
// individual cards were accepted/rejected, the host successfully reached
// and talked to this badge, which is what the indicator reports on.
void recordPush(IPAddress fromIp);

// NotPaired: AuthToken::everPaired() is false — nobody has ever typed a
//   pair code into a host for this badge.
// Connected: paired, and a push landed within the last CONNECTED_WINDOW_MS
//   (~2x the shortest feed interval the ticket named, ~3 minutes).
// Reconnecting: paired, no push yet this boot, but (a) the badge's own
//   reset reason says it restarted ITSELF (ESP_RST_SW — NetWatchdog or an
//   OTA path, never a human pulling power) and (b) it's within
//   RECONNECT_GRACE_MS of that restart. Nexus 453b2f9b (Jared, 19:14): a
//   buyer who sees grey tiles and the word "waiting" right after a reboot
//   they didn't cause reads it as broken; "Reconnecting" is the same grey
//   tile but says the badge already knows it's between a restart and the
//   host's next push, which is accurate and not alarming.
// Waiting: paired, no push that recent, and NOT a fresh self-triggered
//   restart (e.g. a human power-cycled it, or it's been long enough since
//   a self-triggered one that "Reconnecting" would be a stale lie).
State current();

// "Connected" / "Waiting" / "Not paired" — the word shown next to the dot.
const char* stateWord(State s);

// Multi-line text for the tap-to-expand detail view: host IP, time since
// the last push, and the device token's age (see AuthToken::tokenAgeSeconds).
String detailText();

// Just the host IP (or "(none yet)"/"... (not yet this boot)") — the first
// line of detailText(), for callers that show it as a single-line value
// (Nexus 02dd5670's Settings Network tab) rather than the full multi-line
// diagnostic detail.
String hostIpText();

} // namespace ConnectionStatus
