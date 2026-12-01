#pragma once
#include <stdint.h>

// Receives the agent-status payload pushed by
// ops/badge_agent_status_pusher.mjs (Nexus 2d320f39, Badge desk console P2).
//
// Same contract as UsageServer: badge is the display, host owns the data,
// this server holds no credentials and makes no outbound calls of its own.
struct AgentStatusSnapshot {
    bool valid = false;          // false until the first successful POST
    uint32_t receivedAtMs = 0;   // millis() at receipt, for staleness checks

    static constexpr uint8_t MAX_AGENTS = 8;
    static constexpr uint8_t NAME_LEN = 24;
    char runningAgents[MAX_AGENTS][NAME_LEN] = {};
    uint8_t runningAgentCount = 0;

    int32_t shippedToday = -1;   // -1 = not reported
    int32_t failingCount = -1;   // -1 = not reported (host couldn't reach Cortex)
};

namespace AgentStatusServer {

// Registers the /agent-status POST route on the given WebServer-backed HTTP
// listener. Shares the port UsageServer already opened — one badge, one
// HTTP server, two routes — so call this after UsageServer::begin().
void begin();

// Latest snapshot received. valid=false means no push has landed yet —
// apps must render that as "no data", not as zero agents/zero failures.
const AgentStatusSnapshot& latest();

} // namespace AgentStatusServer
