#pragma once
#include <stdint.h>

// Nexus 453b2f9b (RELEASE BLOCKER): 2026-11-30, the desk console's Wi-Fi
// link stayed associated the whole time (UniFi showed it still on the AP,
// -64dBm, ~49,700s uptime) but nothing answered — not HTTP, not even ICMP
// ping. Jared kicking the client from UniFi to force a reconnect didn't
// help either: this firmware never had a disconnect handler, so once the
// AP dropped it there was no code path that ever called WiFi.reconnect()
// again. The only way back was Kevin pulling power.
//
// Three independent layers, cheapest/most-certain first:
//   1. A hardware task watchdog on the loop() task. If lv_timer_handler(),
//      AppManager::tick(), or UsageServer::handleClient() ever wedges
//      (the "blocked task" theory in the ticket), the WDT panics and
//      reboots on its own — this is the only layer that still works if
//      loop() itself is the thing that's stuck.
//   2. A Wi-Fi reconnect-with-backoff state machine driven off
//      WiFi.onEvent()'s disconnect callback, so a disassociation (AP
//      reboot, UniFi-forced kick, RF drop) recovers without a human —
//      this is the DoD's "kick it from UniFi, it comes back within 60s."
//   3. A last-resort soft-reboot for the specific shape of this incident:
//      Wi-Fi reports connected, but the badge can neither reach its
//      gateway (ICMP, via esp_ping — the same check Jared ran by hand)
//      nor has served a single HTTP request, for several minutes
//      straight. That combination is never "just idle" (an idle badge can
//      still ping its gateway); it means the IP stack or the HTTP server
//      task is wedged even though the radio itself is fine, exactly what
//      11:26-11:36 looked like from the outside.
namespace NetWatchdog {

// Call once from setup(), after the station link has come up for the
// first time (i.e. after WiFiProvisioning::begin() returns). Registers the
// WiFi.onEvent disconnect/reconnect handlers and arms the ESP-IDF task
// watchdog on the calling task — which must be the same task that calls
// loop() below on every iteration, since that's the liveness this watchdog
// is actually measuring.
void begin();

// Call every loop() iteration, unconditionally and without delay — this
// is what feeds the task watchdog. Also drives the Wi-Fi reconnect/backoff
// state machine and, at most once every few seconds, the gateway-ping
// check for the soft-reboot fallback above.
void loop();

// UsageServer calls this from every handler that actually served a
// request (GET / included) — the "has anything on the LAN successfully
// talked to this badge recently" half of layer 3 above.
void noteRequestServed();

} // namespace NetWatchdog
