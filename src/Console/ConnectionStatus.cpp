#include "Console/ConnectionStatus.h"
#include "Console/AuthToken.h"
#include <Preferences.h>
#include <esp_system.h>

namespace ConnectionStatus {

namespace {
// "about 3 min" per the ticket — the badge has no visibility into any
// host's configured feed intervals, so rather than guess at "2x the
// shortest one" it just uses the round number Jared offered as the
// equivalent fallback.
constexpr uint32_t CONNECTED_WINDOW_MS = 3UL * 60UL * 1000UL;

// Nexus 453b2f9b round 2: Jared measured the host taking 2-3 minutes to
// notice a fresh reboot and push again. 5 minutes covers that with
// margin without "Reconnecting" lying for long after a restart that, for
// whatever reason, the host never does come back from.
constexpr uint32_t RECONNECT_GRACE_MS = 5UL * 60UL * 1000UL;

constexpr const char* kNamespace = "conn_status";
constexpr const char* kKeyLastHostIp = "last_host";

bool everPushed = false;
uint32_t lastPushMs = 0;
IPAddress lastHostIp;

// Persisted only on change (not on every push) — this badge might get
// pushed every couple minutes for its whole service life, and NVS write
// wear-leveling is a reason to not write what doesn't need writing, not
// a reason this particular write would ever be unsafe.
void persistHostIpIfChanged(IPAddress ip) {
    Preferences p;
    if (!p.begin(kNamespace, false)) return;
    String ipStr = ip.toString();
    if (p.getString(kKeyLastHostIp, "") != ipStr) {
        p.putString(kKeyLastHostIp, ipStr);
    }
    p.end();
}

String persistedHostIp() {
    Preferences p;
    if (!p.begin(kNamespace, true)) return String();
    String ip = p.getString(kKeyLastHostIp, "");
    p.end();
    return ip;
}

// True only for a restart this firmware caused on itself (NetWatchdog or
// an OTA path) — never a human unplugging/replugging, which is
// ESP_RST_POWERON (or ESP_RST_BROWNOUT on a flaky supply), and never a
// crash, which has its own reset reasons. "Reconnecting" should only ever
// describe the gap this firmware itself created.
bool bootedFromSelfTriggeredRestart() {
    return esp_reset_reason() == ESP_RST_SW;
}
} // namespace

void recordPush(IPAddress fromIp) {
    everPushed = true;
    lastPushMs = millis();
    lastHostIp = fromIp;
    persistHostIpIfChanged(fromIp);
}

State current() {
    if (!AuthToken::everPaired()) return State::NotPaired;
    if (everPushed && (millis() - lastPushMs) <= CONNECTED_WINDOW_MS) return State::Connected;
    if (!everPushed && bootedFromSelfTriggeredRestart() && millis() <= RECONNECT_GRACE_MS) {
        return State::Reconnecting;
    }
    return State::Waiting;
}

const char* stateWord(State s) {
    switch (s) {
        case State::Connected:     return "Connected";
        case State::Reconnecting:  return "Reconnecting";
        case State::Waiting:       return "Waiting";
        // Nexus 474052c6 round 2 (Jared): the center tile is now the only
        // home-screen pairing entry point, so its word needs to read as an
        // instruction ("Push to pair"), not a status report ("Not paired").
        default:                return "Push to pair";
    }
}

String hostIpText() {
    if (everPushed) {
        return lastHostIp.toString();
    }
    String persisted = persistedHostIp();
    return persisted.length() ? (persisted + " (not yet this boot)") : String("(none yet)");
}

String detailText() {
    String out;
    out += "Host: ";
    out += hostIpText();

    out += "\nLast push: ";
    if (everPushed) {
        uint32_t ageSec = (millis() - lastPushMs) / 1000;
        out += String(ageSec) + "s ago";
    } else {
        out += "never";
    }

    out += "\nToken age: ";
    uint32_t tokenAgeSec;
    if (AuthToken::tokenAgeSeconds(&tokenAgeSec)) {
        out += String(tokenAgeSec / 3600) + "h";
    } else {
        out += "unknown (clock hasn't synced since this token was created)";
    }
    return out;
}

} // namespace ConnectionStatus
