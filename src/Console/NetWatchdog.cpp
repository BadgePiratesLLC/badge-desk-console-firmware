#include "Console/NetWatchdog.h"
#include "Console/NetWatchdogCore.h"
#include "Hardware/ResetLog.h"
#include <Arduino.h>
#include <WiFi.h>
#include <esp_task_wdt.h>
#include <lwip/ip_addr.h>
#include <lwip/ip4_addr.h>
extern "C" {
#include <ping/ping_sock.h>
}

namespace NetWatchdog {

namespace {

// Layer 1: task watchdog on the loop() task. 20s is comfortably longer
// than any single lv_timer_handler()/handleClient() pass should ever take
// (loop()'s own delay(5) means it's normally called ~200x/s), short
// enough that a real wedge still recovers well inside the DoD's 60s
// re-associate-and-serve window once rebooted.
constexpr uint32_t TASK_WDT_TIMEOUT_S = 20;

// Layer 2: Wi-Fi reconnect/backoff. Same shape as HomeAssistantClient's own
// backoff (1s doubling to a 30s ceiling) — proven pattern in this codebase
// for "keep retrying a flaky link without hammering it."
constexpr uint32_t BACKOFF_START_MS = 1000;
constexpr uint32_t BACKOFF_MAX_MS = 30000;
// If reconnect-with-backoff hasn't gotten the link back inside 5 minutes,
// stop trusting the Wi-Fi driver's own state and fall back on a full
// power-cycle equivalent — matches layer 3's reasoning below.
constexpr uint32_t DISCONNECTED_REBOOT_MS = 5UL * 60UL * 1000UL;

bool wifiWasConnected = false;
volatile uint32_t disconnectedSinceMs = 0; // written from the WiFi event task
uint32_t backoffMs = BACKOFF_START_MS;
uint32_t nextReconnectAttemptMs = 0;

// Layer 3: gateway-ping + no-request-served soft reboot.
constexpr uint32_t GATEWAY_CHECK_INTERVAL_MS = 30UL * 1000UL;
constexpr uint32_t HANG_THRESHOLD_MS = 10UL * 60UL * 1000UL; // 10 minutes of both conditions

// Shared between the loop task, the ping task and the HTTP task: volatile
// 32-bit aligned words (atomic on ESP32). Ages are always taken with
// NetWatchdogCore::ageMs so a stamp newer than "now" cannot wrap (2a727fc5).
volatile uint32_t lastRequestServedMs = 0;
volatile uint32_t lastGatewayOkMs = 0;
uint32_t nextGatewayCheckMs = 0;
volatile bool gatewayPingInFlight = false;
volatile uint32_t pingStartedMs = 0;
// Real ping timeouts since the last reply. A ping that could not be started
// is NOT counted, so a dead ping task can no longer look like a dead gateway.
volatile uint32_t pingTimeoutsSinceOk = 0;
volatile int lastPingStartErr = 0; // 0 = ok, else esp_err_t of the last failed start
// A ping session that never calls on_ping_end would block all later pings.
constexpr uint32_t PING_STUCK_MS = 5000;

uint32_t capMs(uint32_t v, uint32_t cap) { return v > cap ? cap : v; }

void onPingSuccess(esp_ping_handle_t hdl, void*) {
    lastGatewayOkMs = millis();
    pingTimeoutsSinceOk = 0;
    (void)hdl;
}

void onPingTimeout(esp_ping_handle_t hdl, void*) {
    pingTimeoutsSinceOk = pingTimeoutsSinceOk + 1;
    (void)hdl;
}

void onPingEnd(esp_ping_handle_t hdl, void*) {
    esp_ping_delete_session(hdl);
    gatewayPingInFlight = false;
}

// Fire-and-forget: one ICMP echo at the gateway, 800ms timeout. Mirrors
// the exact check Jared ran by hand from AgentMini/GAMINGCRAP during the
// incident ("ping 0/2"), just run from the badge's own side on a timer so
// nobody has to be watching when it happens again.
void kickGatewayPing() {
    if (gatewayPingInFlight) {
        if (NetWatchdogCore::ageMs(millis(), pingStartedMs) < PING_STUCK_MS) return;
        gatewayPingInFlight = false; // stuck session: allow a new one
    }
    IPAddress gw = WiFi.gatewayIP();
    if (gw == IPAddress(0, 0, 0, 0)) return;

    esp_ping_config_t config = ESP_PING_DEFAULT_CONFIG();
    config.count = 1;
    config.timeout_ms = 800;
    IP4_ADDR(&config.target_addr.u_addr.ip4, gw[0], gw[1], gw[2], gw[3]);
    config.target_addr.type = IPADDR_TYPE_V4;

    esp_ping_callbacks_t cbs = {};
    cbs.on_ping_success = onPingSuccess;
    cbs.on_ping_timeout = onPingTimeout;
    cbs.on_ping_end = onPingEnd;

    esp_ping_handle_t hdl = nullptr;
    esp_err_t err = esp_ping_new_session(&config, &cbs, &hdl);
    if (err != ESP_OK) { lastPingStartErr = (int)err; return; }
    pingStartedMs = millis();
    gatewayPingInFlight = true;
    err = esp_ping_start(hdl);
    if (err != ESP_OK) {
        lastPingStartErr = (int)err;
        gatewayPingInFlight = false;
        esp_ping_delete_session(hdl);
    } else {
        lastPingStartErr = 0;
    }
}

void onWifiEvent(WiFiEvent_t event) {
    switch (event) {
        case ARDUINO_EVENT_WIFI_STA_DISCONNECTED:
            if (wifiWasConnected) {
                Serial.println("[netwd] Wi-Fi disconnected, starting reconnect/backoff");
            }
            wifiWasConnected = false;
            if (disconnectedSinceMs == 0) disconnectedSinceMs = millis();
            backoffMs = BACKOFF_START_MS;
            nextReconnectAttemptMs = millis(); // try immediately, then back off
            break;
        case ARDUINO_EVENT_WIFI_STA_GOT_IP:
            if (!wifiWasConnected) {
                Serial.println("[netwd] Wi-Fi (re)connected");
            }
            wifiWasConnected = true;
            disconnectedSinceMs = 0;
            backoffMs = BACKOFF_START_MS;
            // A fresh link deserves a fresh hang-detection window — don't
            // let staleness accumulated while the radio itself was down
            // immediately trip the layer-3 soft-reboot the moment it's
            // back up.
            lastGatewayOkMs = millis();
            pingTimeoutsSinceOk = 0;
            lastRequestServedMs = millis();
            break;
        default:
            break;
    }
}

} // namespace

void begin() {
    esp_task_wdt_init(TASK_WDT_TIMEOUT_S, true /* panic -> reboot */);
    esp_task_wdt_add(nullptr); // nullptr = calling task, i.e. the loop() task

    wifiWasConnected = (WiFi.status() == WL_CONNECTED);
    uint32_t now = millis();
    lastRequestServedMs = now;
    lastGatewayOkMs = now;
    nextGatewayCheckMs = now;

    WiFi.onEvent(onWifiEvent);
}

void loop() {
    esp_task_wdt_reset();

    uint32_t now = millis();

    if (WiFi.status() != WL_CONNECTED) {
        if (now >= nextReconnectAttemptMs) {
            Serial.printf("[netwd] attempting Wi-Fi reconnect (next backoff %lums)\n", (unsigned long)backoffMs);
            WiFi.reconnect();
            nextReconnectAttemptMs = now + backoffMs;
            backoffMs = capMs(backoffMs * 2, BACKOFF_MAX_MS);
        }
        if (disconnectedSinceMs != 0 && NetWatchdogCore::ageMs(now, disconnectedSinceMs) > DISCONNECTED_REBOOT_MS) {
            Serial.println("[netwd] Wi-Fi down for 5+ min despite reconnect/backoff, rebooting");
            ResetLog::record("netwd-disconnected-5min");
            ESP.restart();
        }
        return; // layer 3 only makes sense once the link itself is up
    }

    if (now >= nextGatewayCheckMs) {
        nextGatewayCheckMs = now + GATEWAY_CHECK_INTERVAL_MS;
        kickGatewayPing();
    }

    // Read the shared stamps once, after kickGatewayPing, so "now" is never
    // older than a stamp by more than the age helper already forgives.
    uint32_t reqMs = lastRequestServedMs;
    uint32_t okMs = lastGatewayOkMs;
    uint32_t timeouts = pingTimeoutsSinceOk;
    now = millis();
    if (NetWatchdogCore::shouldRestart(now, reqMs, okMs, timeouts, HANG_THRESHOLD_MS)) {
        Serial.println("[netwd] Wi-Fi reports connected but no request served and gateway "
                        "unreachable for 10+ min, soft-rebooting");
        char cause[72];
        NetWatchdogCore::formatCause(cause, sizeof cause, now, reqMs, okMs,
                                     gatewayPingInFlight, lastPingStartErr, timeouts);
        ResetLog::record(cause);
        ESP.restart();
    }
}

void noteRequestServed() {
    lastRequestServedMs = millis();
}

} // namespace NetWatchdog
