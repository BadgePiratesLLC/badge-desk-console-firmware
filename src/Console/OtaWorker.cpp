#include "Console/OtaWorker.h"
#include "Console/UsageServer.h"
#include "Console/AuthToken.h"
#include "Console/SleepManager.h"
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

// Nexus d2f116ae (ad98fbf6 AC#3 second half): "install on a tap, OR
// automatically during the night-mode window — never mid-use without
// asking." isBacklightOff() is the "never mid-use" guard: it's false
// whenever a tap has woken the screen (SleepManager::noteActivity()), even
// during the night window's own 60s wake grace, so this can never fire out
// from under someone looking at the badge.
//
// autoInstallAttempted limits this to one attempt per night window, not
// one attempt per sleep - it resets when inNightWindow() goes false, which
// happens every window regardless of whether anything ever woke the
// screen. Resetting on isBacklightOff() instead would leave a console that
// never gets tapped (idle-timeout sleep, no night-induced wake) stuck
// suppressed across every subsequent night after a single failed
// download.
bool autoInstallAttempted = false;

void maybeAutoInstall() {
    if (!SleepManager::inNightWindow()) {
        autoInstallAttempted = false;
        return;
    }
    if (autoInstallAttempted) return;
    if (!SleepManager::isBacklightOff()) return;
    if (OTA::installInProgress()) return; // already running via another path
    if (inFlight) return; // don't race a manual/periodic manifest check
    if (availableVersionBuf[0] == '\0') return;

    autoInstallAttempted = true;
    String toInstall = availableVersionBuf;
    // Same signed verify-then-Update.end path the on-device tap and
    // /ota-update use (OTA::installUpdate() doc comment) — success ends in
    // ESP.restart() and never returns here; only a failed install does.
    OTA::installUpdate(toInstall);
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
        maybeAutoInstall();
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

    // Nexus d2f116ae: lets the host show "will install tonight" instead of
    // requiring a tap. autoInstall mirrors whether the night schedule is on
    // at all (the gate maybeAutoInstall() actually checks) rather than the
    // instant-by-instant inNightWindow(), so the host doesn't flip it
    // on/off every poll as the clock crosses the window's edges.
    doc["autoInstall"] = SleepManager::nightScheduleEnabled();
    if (SleepManager::nightScheduleEnabled()) {
        char windowBuf[12];
        snprintf(windowBuf, sizeof(windowBuf), "%02u:00-%02u:00",
            SleepManager::nightScheduleStartHour(), SleepManager::nightScheduleEndHour());
        doc["nextWindow"] = windowBuf;
    } else {
        doc["nextWindow"] = nullptr;
    }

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
