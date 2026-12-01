#include "Console/OtaWorker.h"
#include "Console/UsageServer.h"
#include "Console/AuthToken.h"
#include "QA/ota.hpp"
#include "Hardware/BadgeVersion.h"
#include <ArduinoJson.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <freertos/queue.h>

namespace OtaWorker {

namespace {

// Gap #4 (Kevin 2026-11-26): "the console only checks for an update when it
// powers on" - every release this week needed a manual unplug/replug.
constexpr uint32_t CHECK_INTERVAL_MS = 6UL * 60UL * 60UL * 1000UL; // 6h
constexpr uint32_t QUEUE_POLL_MS = 500; // how often the task wakes to re-check the periodic interval

QueueHandle_t requestQueue = nullptr;
volatile bool inFlight = false;
char availableVersionBuf[16] = ""; // "" = none known newer / no check completed yet

void doOneCheck() {
    inFlight = true;
    String newer = OTA::checkForNewerVersion();
    strncpy(availableVersionBuf, newer.c_str(), sizeof(availableVersionBuf) - 1);
    availableVersionBuf[sizeof(availableVersionBuf) - 1] = '\0';
    inFlight = false;
}

void workerTask(void*) {
    // First periodic check is a full CHECK_INTERVAL_MS after boot, not
    // immediate - checkOTABootSafe() already covered "is there an update"
    // for this boot moments earlier in setup().
    uint32_t lastCheckMs = millis();
    for (;;) {
        uint8_t dummy;
        bool manual = xQueueReceive(requestQueue, &dummy, pdMS_TO_TICKS(QUEUE_POLL_MS)) == pdTRUE;
        uint32_t now = millis();
        if (manual || (now - lastCheckMs) >= CHECK_INTERVAL_MS) {
            lastCheckMs = now;
            doOneCheck();
        }
    }
}

// --- Remote endpoints (Nexus ad98fbf6) — host's per-device "Update now" ---
// Same shared WebServer/AuthToken gate UsageServer's own /cards POST uses;
// see OtaWorker.h's doc comment for the three routes' shapes.

void handleStatusGet() {
    WebServer& server = UsageServer::httpServer();
    if (!AuthToken::requireValid(server)) return;

    JsonDocument doc;
    doc["currentVersion"] = BADGE_VERSION;
    if (availableVersionBuf[0] != '\0') {
        doc["availableVersion"] = availableVersionBuf;
    } else {
        doc["availableVersion"] = nullptr;
    }
    doc["checking"] = inFlight;
    String out;
    serializeJson(doc, out);
    server.send(200, "application/json", out);
}

void handleCheckPost() {
    WebServer& server = UsageServer::httpServer();
    if (server.method() != HTTP_POST) {
        server.send(405, "text/plain", "POST only");
        return;
    }
    if (!AuthToken::requireValid(server)) return;

    bool started = requestCheckNow();
    JsonDocument doc;
    doc["ok"] = true;
    // false just means a check (manual or the periodic one) was already
    // in flight, not an error — caller can still poll /ota-status for it.
    doc["started"] = started;
    String out;
    serializeJson(doc, out);
    server.send(200, "application/json", out);
}

void handleUpdatePost() {
    WebServer& server = UsageServer::httpServer();
    if (server.method() != HTTP_POST) {
        server.send(405, "text/plain", "POST only");
        return;
    }
    if (!AuthToken::requireValid(server)) return;

    if (availableVersionBuf[0] == '\0') {
        server.send(409, "application/json",
            "{\"ok\":false,\"error\":\"no update available - POST /ota-check first\"}");
        return;
    }

    // Same full-screen, do-not-power-off download/flash the on-device tap
    // uses (CardApp's updateRowClickedHandler calls this exact function) -
    // blocks this handler, and this task, until it's done. A successful
    // install ends in ESP.restart() inside installUpdate() itself, so this
    // line is only ever reached after a FAILED install; the badge is still
    // on its current, unmodified firmware in that case.
    String toInstall = availableVersionBuf;
    OTA::installUpdate(toInstall);
    server.send(502, "application/json",
        "{\"ok\":false,\"error\":\"update download/flash failed - still running current firmware\"}");
}

} // namespace

void begin() {
    requestQueue = xQueueCreate(1, sizeof(uint8_t));
    // Core 0, same reasoning as ActionWorker::begin(): keep this task's
    // blocking HTTPS call off core 1, where lv_timer_handler() runs.
    xTaskCreatePinnedToCore(workerTask, "ota_worker", 8192, nullptr, 1, nullptr, 0);

    UsageServer::httpServer().on("/ota-status", HTTP_GET, handleStatusGet);
    UsageServer::httpServer().on("/ota-check", HTTP_POST, handleCheckPost);
    UsageServer::httpServer().on("/ota-update", HTTP_POST, handleUpdatePost);
}

bool requestCheckNow() {
    if (!requestQueue || inFlight) return false;
    uint8_t dummy = 1;
    return xQueueSend(requestQueue, &dummy, 0) == pdTRUE;
}

bool checkInFlight() {
    return inFlight;
}

bool availableVersion(String& outVersion) {
    if (availableVersionBuf[0] == '\0') return false;
    outVersion = availableVersionBuf;
    return true;
}

} // namespace OtaWorker
