#include "Console/WiFiChangeManager.h"
#include "Console/WiFiProvisioning.h"
#include "Console/Mdns.h"
#include <WiFi.h>

namespace WiFiChangeManager {

namespace {
constexpr uint32_t kConnectTimeoutMs = 30000;  // spec: "cannot join within about 30s"
constexpr uint32_t kRollbackTimeoutMs = 15000;  // the old network is known-good, doesn't need as long
constexpr uint32_t kCooldownMs = 30000;  // Mudge: rate-limit this route like /pair
// Nexus 4c522109 hardware verify (Gilfoyle, 2026-12-01): WiFi.begin() tears
// down the STA link (esp_wifi_disconnect) and/or restarts DHCP on the STA
// netif (set_esp_interface_ip) synchronously — even for an identical config —
// which killed the POST /wifi 202 before it left the badge. The host saw a
// 5s abort and reported "Could not reach" on every attempt (3/3 on Kevin's
// unit) while the badge was in fact switching. Hold the radio change until
// the 202 has had time to flush on the old link.
constexpr uint32_t kStartDelayMs = 750;

enum class Phase : uint8_t { None, PendingStart, AttemptingNew, RollingBack };

State currentState = State::Idle;
Phase phase = Phase::None;
uint32_t deadlineMs = 0;
uint32_t resolvedAtMs = 0;
uint32_t startAtMs = 0;
// WiFi.status() is fed by async driver events, so for a tick or more after
// WiFi.begin() switches config it can still read WL_CONNECTED from the OLD
// association. Only trust WL_CONNECTED once the link has been seen down
// since the last WiFi.begin() — otherwise a bogus SSID could be "confirmed"
// and persisted off the stale bit. (begin() returning WL_CONNECTED outright
// means the config was identical and the driver never dropped: that's a
// genuine connect, handled below.)
bool sawLinkDrop = false;

String pendingSsid;      // new network — cleared the instant the attempt resolves
String pendingPassword;  // new network's password — never logged, cleared same time as above
String oldSsid;
String oldPassword;      // the known-good fallback — cleared the instant the attempt resolves
String lastAttemptedSsid; // SSID only (not secret) — survives resolution for GET /wifi-status

void clearPending() {
    pendingSsid = "";
    pendingPassword = "";
    oldSsid = "";
    oldPassword = "";
    phase = Phase::None;
}
} // namespace

bool busy() {
    if (currentState == State::Connecting) return true;
    if (currentState != State::Idle && (int32_t)(millis() - (resolvedAtMs + kCooldownMs)) < 0) return true;
    return false;
}

bool begin(const String& ssid, const String& password) {
    if (busy() || ssid.isEmpty()) return false;

    String savedSsid, savedPassword;
    if (!WiFiProvisioning::savedCredentials(savedSsid, savedPassword)) {
        // No known-good network to roll back to — refuse rather than risk
        // stranding the badge with no fallback at all.
        return false;
    }

    oldSsid = savedSsid;
    oldPassword = savedPassword;
    pendingSsid = ssid;
    pendingPassword = password;
    lastAttemptedSsid = ssid;

    // Don't touch the radio here — the caller still has to send its 202 on
    // the current link. tick() starts the attempt after kStartDelayMs.
    phase = Phase::PendingStart;
    currentState = State::Connecting;
    startAtMs = millis() + kStartDelayMs;
    return true;
}

namespace {
void startAttempt(const String& ssid, const String& password, uint32_t timeoutMs) {
    deadlineMs = millis() + timeoutMs;
    if (WiFi.status() == WL_CONNECTED && WiFi.SSID() == ssid && WiFi.psk() == password) {
        // Already associated with exactly these credentials — nothing to
        // switch. Skip WiFi.begin() (it would only bounce DHCP) and let the
        // next tick() resolve this as a genuine connect.
        sawLinkDrop = true;
        return;
    }
    // Can't use WiFi.begin()'s return value to detect "same config": on a
    // config change it ends with status(), which may still be the stale
    // WL_CONNECTED bit from the old association.
    sawLinkDrop = false;
    WiFi.begin(ssid.c_str(), password.c_str());
}
} // namespace

void tick() {
    if (currentState != State::Connecting) return;

    if (phase == Phase::PendingStart) {
        if ((int32_t)(millis() - startAtMs) < 0) return;
        phase = Phase::AttemptingNew;
        startAttempt(pendingSsid, pendingPassword, kConnectTimeoutMs);
        return;
    }

    wl_status_t st = WiFi.status();
    if (st != WL_CONNECTED) sawLinkDrop = true;

    if (st == WL_CONNECTED && sawLinkDrop) {
        if (phase == Phase::AttemptingNew) {
            WiFiProvisioning::persistCredentials(pendingSsid, pendingPassword);
            currentState = State::Connected;
        } else { // RollingBack landed back on the old network
            currentState = State::RolledBack;
        }
        Mdns::restart();
        resolvedAtMs = millis();
        clearPending();
        return;
    }

    if ((int32_t)(millis() - deadlineMs) < 0) return; // still waiting, not timed out yet

    if (phase == Phase::AttemptingNew) {
        // New network didn't take within the window — roll back to the
        // known-good one. Stay in State::Connecting while this is in
        // flight so busy()/GET-/wifi-status don't report a false Connected
        // or RolledBack before the rollback attempt itself has landed.
        phase = Phase::RollingBack;
        startAttempt(oldSsid, oldPassword, kRollbackTimeoutMs);
        return;
    }

    // Rollback itself didn't land within its own window either — nothing
    // more a single radio can do here. Report RolledBack anyway (best
    // effort/accurate-enough: the new credentials were never persisted, so
    // a reboot will retry the OLD network per WiFiProvisioning::begin())
    // rather than leave the host polling "connecting" forever.
    Mdns::restart();
    currentState = State::RolledBack;
    resolvedAtMs = millis();
    clearPending();
}

State state() {
    return currentState;
}

const String& attemptedSsid() {
    return lastAttemptedSsid;
}

} // namespace WiFiChangeManager
