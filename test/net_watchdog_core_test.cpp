// Host test for Console/NetWatchdogCore (Nexus 2a727fc5).
//   g++ -std=c++17 -I include -o /tmp/net_watchdog_core_test test/net_watchdog_core_test.cpp
#include "Console/NetWatchdogCore.h"
#include <cstdio>
#include <cstring>

static int failures = 0;
static void check(bool c, const char* l) {
    if (!c) { std::fprintf(stderr, "FAIL: %s\n", l); failures++; } else std::printf("ok: %s\n", l);
}

// The pre-fix arithmetic, kept to show the +1 ms case really tripped it.
static bool oldUnreachable(uint32_t now, uint32_t ok, uint32_t th) { return (now - ok) > th; }

int main() {
    const uint32_t TH = 600000;
    uint32_t now = 1000000;
    // Reply stored 1 ms after now was read.
    check(oldUnreachable(now, now + 1, TH), "old code: +1 ms stamp reads as unreachable (the bug)");
    check(NetWatchdogCore::ageMs(now, now + 1) == 0, "age of a newer stamp is 0");
    check(!NetWatchdogCore::gatewayUnreachable(now, now + 1, 1, TH), "+1 ms: gateway NOT unreachable");
    check(!NetWatchdogCore::shouldRestart(now, 0, now + 1, 1, TH), "+1 ms, no requests: no restart");
    // Rollover: stamp just before wrap, now just after.
    check(NetWatchdogCore::ageMs(5, 0xFFFFFFFFu) == 6, "age across millis rollover");
    // Real outage restarts.
    check(NetWatchdogCore::shouldRestart(now, now - TH - 1, now - TH - 1, 3, TH), "real outage: restart");
    // Old reply but no real timeout (ping never started): no restart.
    check(!NetWatchdogCore::shouldRestart(now, now - TH - 1, now - TH - 1, 0, TH), "ping never ran: no restart");
    // Recent request protects.
    check(!NetWatchdogCore::shouldRestart(now, now - 1000, now - TH - 1, 3, TH), "recent request: no restart");
    char buf[96];
    NetWatchdogCore::formatCause(buf, sizeof buf, now, now - 5000, now - 7000, true, -1, 2);
    check(!std::strcmp(buf, "netwd-hang-10min gw=7s req=5s fl=1 err=-1 to=2"), "cause text");
    return failures ? 1 : 0;
}
