#include "Console/Mdns.h"
#include "Console/DeviceName.h"
#include <ESPmDNS.h>
#include <Arduino.h>

namespace Mdns {

namespace {
bool started = false;

String currentHostname() {
    String label = DeviceName::sanitizeForHostnameLabel(DeviceName::get());
    String host = "desk-console-" + label;
    if (host.length() > 32) host = host.substring(0, 32);
    return host;
}

bool advertise() {
    String hostname = currentHostname();
    if (!MDNS.begin(hostname.c_str())) {
        Serial.println("[mdns] MDNS.begin() failed — use the IP shown on-screen instead");
        return false;
    }
    // "http" so a plain browser hit on http://<name>.local/ works (existing
    // behavior); "badgeconsole" so badge-console-host's mdns.mjs browse for
    // "_badgeconsole._tcp.local" actually resolves this device (Nexus
    // 4c522109 — that browse call was inert until this line existed).
    MDNS.addService("http", "tcp", 80);
    MDNS.addService("badgeconsole", "tcp", 80);
    Serial.printf("[mdns] advertising http://%s.local/\n", hostname.c_str());
    return true;
}
} // namespace

bool begin() {
    started = advertise();
    return started;
}

bool restart() {
    if (started) {
        MDNS.end();
        started = false;
    }
    started = advertise();
    return started;
}

} // namespace Mdns
