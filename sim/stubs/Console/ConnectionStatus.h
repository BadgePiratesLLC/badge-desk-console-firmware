#pragma once
#include "ArduinoCompat.h"
// Host-sim stand-in for include/Console/ConnectionStatus.h (Nexus
// 7175f3fc). The real module reads AuthToken's persisted pairing state and
// UsageServer's push history, neither of which this native build has.
//
// Nexus 474052c6: sim_main.cpp now needs to render both the unpaired
// "push to pair" center tile (CardApp::isPaired() branches on this) and
// the normal paired/connected one for the same binary, so current() reads
// a settable override rather than a single hardcoded "Connected" —
// simStateOverride() defaults to Connected (every pre-474052c6 render
// target relied on that default and is unaffected), set explicitly by
// whichever sim_main.cpp scenario needs NotPaired instead.
namespace ConnectionStatus {
enum class State { NotPaired, Waiting, Reconnecting, Connected };
inline State& simStateOverride() { static State s = State::Connected; return s; }
inline State current() { return simStateOverride(); }
inline const char* stateWord(State s) {
    switch (s) {
        case State::Connected:    return "Connected";
        case State::Reconnecting: return "Reconnecting";
        case State::Waiting:      return "Waiting";
        // Nexus 474052c6 round 2: kept in sync with the real
        // src/Console/ConnectionStatus.cpp's stateWord() (Jared: center
        // tile reads "Push to pair", not "Not paired").
        default:                return "Push to pair";
    }
}
inline String detailText() { return "Host: 192.0.2.1\nLast push: 12s ago\nToken age: 3h"; }
inline String hostIpText() { return "192.0.2.1"; }
} // namespace ConnectionStatus
