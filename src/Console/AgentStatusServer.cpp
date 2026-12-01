#include "Console/AgentStatusServer.h"
#include "Console/UsageServer.h"
#include <ArduinoJson.h>
#include <string.h>

namespace AgentStatusServer {

namespace {
AgentStatusSnapshot snapshot;

void handleAgentStatusPost() {
    WebServer& server = UsageServer::httpServer();
    if (server.method() != HTTP_POST) {
        server.send(405, "text/plain", "POST only");
        return;
    }
    JsonDocument doc; // ArduinoJson v7 — sizes itself
    DeserializationError err = deserializeJson(doc, server.arg("plain"));
    if (err) {
        server.send(400, "text/plain", "bad json");
        return;
    }

    JsonArrayConst agents = doc["runningAgents"].as<JsonArrayConst>();
    uint8_t count = 0;
    for (JsonVariantConst a : agents) {
        if (count >= AgentStatusSnapshot::MAX_AGENTS) break;
        const char* name = a.as<const char*>();
        if (!name) continue;
        strncpy(snapshot.runningAgents[count], name, AgentStatusSnapshot::NAME_LEN - 1);
        snapshot.runningAgents[count][AgentStatusSnapshot::NAME_LEN - 1] = '\0';
        count++;
    }
    snapshot.runningAgentCount = count;

    // -1 preserved as "not reported" rather than fabricated as 0 — mirrors
    // UsageServer's optional-field convention.
    snapshot.shippedToday = doc["shippedToday"].is<int>() ? doc["shippedToday"].as<int>() : -1;
    snapshot.failingCount = doc["failingCount"].is<int>() ? doc["failingCount"].as<int>() : -1;
    snapshot.receivedAtMs = millis();
    snapshot.valid = true;

    server.send(200, "text/plain", "ok");
}
} // namespace

void begin() {
    UsageServer::httpServer().on("/agent-status", HTTP_POST, handleAgentStatusPost);
}

const AgentStatusSnapshot& latest() {
    return snapshot;
}

} // namespace AgentStatusServer
