#include "Console/ActionClient.h"
#include "Console/AuthToken.h"
#include <WiFiClient.h>
#include <Arduino.h>
#include <freertos/FreeRTOS.h>

namespace ActionClient {

namespace {
IPAddress hostIp;
uint16_t hostPort = 0;
bool haveHost = false;

// Nexus de310768: recordHost() is called from UsageServer's POST /cards
// handler on the UI task, while postToHost() below now runs on
// ActionWorker's dedicated task — two tasks touching the same
// IPAddress/uint16_t/bool trio. The critical sections here are too short
// to matter for latency (no I/O inside either one) and exist purely to
// stop a torn read of hostIp handing postToHost() a half-old/half-new
// address.
portMUX_TYPE hostLock = portMUX_INITIALIZER_UNLOCKED;
}

void recordHost(IPAddress ip, uint16_t actionPort) {
    if (actionPort == 0) return; // host didn't send X-Action-Port — nothing to call back to
    if (!haveHost || ip != hostIp || actionPort != hostPort) {
        Serial.printf("[action] callback host learned: %s:%u\n", ip.toString().c_str(), actionPort);
    }
    portENTER_CRITICAL(&hostLock);
    hostIp = ip;
    hostPort = actionPort;
    haveHost = true;
    portEXIT_CRITICAL(&hostLock);
}

bool hasHost() { return haveHost; }

// Nexus ba0be49a: the only other signal anyone had for "did the badge even
// try to send the tap" was a Windows-side nc probe and a firewall rule
// check — neither one shows what the badge itself did. postToHost()'s
// trace lines are the badge's half of that, print over USB serial
// regardless of whether the call ever reaches the host, so a bench session
// with a serial monitor can tell "never tried" from "tried, host
// unreachable" from "tried, got a non-2xx back" apart.
//
// Shared by sendAction() and sendEdit() (Nexus 281ee5a2 slice 2) — both are
// "POST a small JSON body to the recorded host, carrying the shared
// AuthToken, and report back the HTTP status" with only the path and body
// differing. tag is just for the serial trace lines.
int postToHost(const char* tag, const char* path, const char* body) {
    portENTER_CRITICAL(&hostLock);
    IPAddress ip = hostIp;
    uint16_t port = hostPort;
    bool have = haveHost;
    portEXIT_CRITICAL(&hostLock);

    if (!have) {
        Serial.printf("[action] %s dropped: no host recorded yet (no /cards push with X-Action-Port received this boot)\n", tag);
        return 0;
    }

    Serial.printf("[action] sending %s to %s:%u%s\n", tag, ip.toString().c_str(), port, path);

    // Nexus de310768: 2s connect + 2s response, down from 3s+3s — this now
    // runs on ActionWorker's task, not the UI task, so the UI is never
    // blocked by it either way, but the ticket's own spec ("timeouts of 2s
    // or less") still applies: a slower ceiling here means a slower-to-
    // reconnect worker task for the NEXT tap/edit after an unreachable host.
    WiFiClient client;
    client.setTimeout(2000);
    if (!client.connect(ip, port)) {
        Serial.printf("[action] %s failed: could not connect to %s:%u\n", tag, ip.toString().c_str(), port);
        return 0;
    }

    size_t bodyLen = strlen(body);
    client.print(String("POST ") + path + " HTTP/1.1\r\n" +
                 "Host: " + ip.toString() + "\r\n" +
                 "Content-Type: application/json\r\n" +
                 "X-Auth-Token: " + AuthToken::get() + "\r\n" +
                 "Content-Length: " + bodyLen + "\r\n" +
                 "Connection: close\r\n\r\n" + body);

    uint32_t start = millis();
    while (client.connected() && !client.available() && millis() - start < 2000) {
        delay(10);
    }
    if (!client.available()) {
        client.stop();
        Serial.printf("[action] %s failed: connected but got no response within 2s\n", tag);
        return 0;
    }
    String statusLine = client.readStringUntil('\n');
    client.stop();

    // "HTTP/1.1 200 ok\r" — pull the 3-digit code out between the two
    // spaces rather than fully parsing the status line.
    int sp = statusLine.indexOf(' ');
    if (sp < 0) {
        Serial.printf("[action] %s failed: unparseable response status line\n", tag);
        return 0;
    }
    int code = statusLine.substring(sp + 1, sp + 4).toInt();
    Serial.printf("[action] %s -> HTTP %d (%s)\n", tag, code, (code >= 200 && code < 300) ? "ok" : "failed");
    return code;
}

bool sendAction(const char* cardId) {
    if (!cardId || !cardId[0]) {
        Serial.printf("[action] tap dropped: empty card id\n");
        return false;
    }
    String body = String("{\"id\":\"") + cardId + "\"}";
    int code = postToHost("tap", "/action", body.c_str());
    return code >= 200 && code < 300;
}

bool sendEdit(const char* bodyJson, int* statusOut) {
    int code = bodyJson ? postToHost("edit", "/edit", bodyJson) : 0;
    if (statusOut) *statusOut = code;
    return code >= 200 && code < 300;
}

bool sendMove(const char* bodyJson, int* statusOut) {
    int code = bodyJson ? postToHost("move", "/move", bodyJson) : 0;
    if (statusOut) *statusOut = code;
    return code >= 200 && code < 300;
}

bool sendAdd(const char* bodyJson, int* statusOut) {
    int code = bodyJson ? postToHost("add", "/add", bodyJson) : 0;
    if (statusOut) *statusOut = code;
    return code >= 200 && code < 300;
}

} // namespace ActionClient
