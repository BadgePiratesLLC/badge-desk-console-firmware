#include "Console/NetWatchdog.h"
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
uint32_t disconnectedSinceMs = 0;
uint32_t backoffMs = BACKOFF_START_MS;
uint32_t nextReconnectAttemptMs = 0;

// Layer 3: gateway-ping + no-request-served soft reboot.
constexpr uint32_t GATEWAY_CHECK_INTERVAL_MS = 30UL * 1000UL;
constexpr uint32_t HANG_THRESHOLD_MS = 10UL * 60UL * 1000UL; // 10 minutes of both conditions

uint32_t lastRequestServedMs = 0;
uint32_t lastGatewayOkMs = 0;
uint32_t nextGatewayCheckMs = 0;
bool gatewayPingInFlight = false;

uint32_t capMs(uint32_t v, uint32_t cap) { return v > cap ? cap : v; }

void onPingSuccess(esp_ping_handle_t hdl, void*) {
    lastGatewayOkMs = millis();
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
    if (gatewayPingInFlight) return;
    IPAddress gw = WiFi.gatewayIP();
    if (gw == IPAddress(0, 0, 0, 0)) return;

    esp_ping_config_t config = ESP_PING_DEFAULT_CONFIG();
    config.count = 1;
    config.timeout_ms = 800;
    IP4_ADDR(&config.target_addr.u_addr.ip4, gw[0], gw[1], gw[2], gw[3]);
    config.target_addr.type = IPADDR_TYPE_V4;

    esp_ping_callbacks_t cbs = {};
    cbs.on_ping_success = onPingSuccess;
    cbs.on_ping_end = onPingEnd;

    esp_ping_handle_t hdl = nullptr;
    if (esp_ping_new_session(&config, &cbs, &hdl) != ESP_OK) return;
    gatewayPingInFlight = true;
    if (esp_ping_start(hdl) != ESP_OK) {
        gatewayPingInFlight = false;
        esp_ping_delete_session(hdl);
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
        if (disconnectedSinceMs != 0 && now - disconnectedSinceMs > DISCONNECTED_REBOOT_MS) {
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

    bool noRequestServed = (now - lastRequestServedMs) > HANG_THRESHOLD_MS;
    bool gatewayUnreachable = (now - lastGatewayOkMs) > HANG_THRESHOLD_MS;
    if (noRequestServed && gatewayUnreachable) {
        Serial.println("[netwd] Wi-Fi reports connected but no request served and gateway "
                        "unreachable for 10+ min, soft-rebooting");
        ResetLog::record("netwd-hang-10min");
        ESP.restart();
    }
}

void noteRequestServed() {
    lastRequestServedMs = millis();
}

} // namespace NetWatchdog
