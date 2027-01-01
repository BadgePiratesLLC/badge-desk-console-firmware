#include "Console/ActionWorker.h"
#include "Console/ActionClient.h"
#include "Console/HomeAssistantClient.h"
#include "Console/FeedClient.h"
#include "Console/RoomRemoteLink.h"
#include "Console/UsageServer.h"
#include "Console/AuthToken.h"
#include <Arduino.h>
#include <ArduinoJson.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <freertos/queue.h>
#include <string.h>

namespace ActionWorker {

namespace {

struct Request {
    char cardId[CardStore::Card::ID_LEN] = "";
    // Nexus 3844dcbc: >= 0 means "TV Room remote button", value is a
    // RoomRemoteLink::Action; cardId is then unused.
    int16_t remote = -1;
};

constexpr size_t QUEUE_LEN = 4; // a desk badge is tapped a handful of times a minute, not a hot path
// How often to service HomeAssistantClient::loop() and FeedClient::loop()
// between taps. FeedClient::loop() is a no-op call most ticks (it only
// actually opens a TLS session when one of its own, much coarser,
// per-feed intervals is due — see FeedClient.cpp) so sharing this fast
// cadence just means a due feed never waits behind an idle outer timer.
constexpr uint32_t HA_PUMP_INTERVAL_MS = 50;

QueueHandle_t requestQueue = nullptr;
QueueHandle_t resultQueue = nullptr;

Result lastResult;
bool haveLastResult = false;
uint32_t lastResultAtMs = 0;

// Same routing CardApp used to do inline in sendButtonAction() (Nexus
// 06dd5936 STEP 2): an id that's in HomeAssistantClient's watch-list is an
// HA entity_id and goes HA-direct; anything else is an opaque host-assigned
// id and goes to the host's /action. isManagedEntity() is a pure id-
// membership check against the configured watch-list — no network call, no
// dependency on whether the HA link happens to be up right now — so this
// decision is deterministic for a given pairing, exactly what Jared asked
// for on Nexus ba0be49a's rescope: "prefer HA-direct when configured, host
// fallback otherwise."
void runOne(const Request& req) {
    Result res;
    if (req.remote >= 0) {
        snprintf(res.cardId, sizeof(res.cardId), "rr:%d", (int)req.remote);
        snprintf(res.target, sizeof(res.target), "room-remote:%d", (int)req.remote);
        res.ok = RoomRemoteLink::perform((RoomRemoteLink::Action)req.remote);
        lastResult = res;
        haveLastResult = true;
        lastResultAtMs = millis();
        xQueueSend(resultQueue, &res, 0);
        return;
    }
    strncpy(res.cardId, req.cardId, sizeof(res.cardId) - 1);

    bool haManaged = HomeAssistantClient::isManagedEntity(req.cardId);
    if (haManaged) {
        snprintf(res.target, sizeof(res.target), "ha-direct:%s", req.cardId);
        res.ok = HomeAssistantClient::handleTap(req.cardId);
    } else {
        snprintf(res.target, sizeof(res.target), "host-action:%s", req.cardId);
        res.ok = ActionClient::sendAction(req.cardId);
    }

    Serial.printf("[action-worker] %s -> %s\n", res.target, res.ok ? "ok" : "failed");

    lastResult = res;
    haveLastResult = true;
    lastResultAtMs = millis();

    // Bounded, zero-wait: the result queue is the same depth as the
    // request queue, so it can only be full if the UI task has stopped
    // calling poll() entirely — in that case dropping the oldest-pending
    // notification is better than this task ever blocking.
    xQueueSend(resultQueue, &res, 0);
}

void workerTask(void*) {
    uint32_t lastHaPumpMs = 0;
    for (;;) {
        Request req;
        // Block up to HA_PUMP_INTERVAL_MS waiting for a tap; either way,
        // fall through below and give HomeAssistantClient a turn. This is
        // the only place HomeAssistantClient::loop() runs now — see the
        // header comment on why that keeps every HA-sourced CardStore
        // write on one task instead of two.
        if (xQueueReceive(requestQueue, &req, pdMS_TO_TICKS(HA_PUMP_INTERVAL_MS)) == pdTRUE) {
            runOne(req);
        }
        // Nexus ae06dfe9 (Codex PR #18 P1): applies a queued /ha-config
        // POST on this task too, every iteration rather than throttled to
        // HA_PUMP_INTERVAL_MS — the HTTP handler blocks waiting for it, so
        // picking it up promptly matters the same way a tap result does.
        HomeAssistantClient::pumpConfigRequests();
        uint32_t now = millis();
        if (now - lastHaPumpMs >= HA_PUMP_INTERVAL_MS) {
            HomeAssistantClient::loop();
            FeedClient::loop();
            RoomRemoteLink::loop();
            lastHaPumpMs = now;
        }
    }
}

void handleActionStatusGet() {
    WebServer& server = UsageServer::httpServer();
    if (!AuthToken::requireValid(server)) return;

    JsonDocument doc;
    doc["hasResult"] = haveLastResult;
    if (haveLastResult) {
        doc["cardId"] = lastResult.cardId;
        doc["target"] = lastResult.target;
        doc["ok"] = lastResult.ok;
        doc["ageMs"] = millis() - lastResultAtMs;
    }
    String out;
    serializeJson(doc, out);
    server.send(200, "application/json", out);
}

} // namespace

void begin() {
    requestQueue = xQueueCreate(QUEUE_LEN, sizeof(Request));
    resultQueue = xQueueCreate(QUEUE_LEN, sizeof(Result));

    // Core 0 (WiFi/LWIP's own core on a dual-core S3) rather than core 1,
    // where Arduino's loopTask — and therefore every lv_timer_handler()
    // call that actually draws the screen — runs by default. Pinning here
    // means this task's blocking HTTP/WS calls genuinely never contend
    // with the UI task for CPU time, not just "usually don't."
    xTaskCreatePinnedToCore(workerTask, "action_worker", 8192, nullptr, 1, nullptr, 0);

    UsageServer::httpServer().on("/action-status", HTTP_GET, handleActionStatusGet);
}

bool submit(const char* cardId) {
    if (!requestQueue) return false;
    Request req;
    strncpy(req.cardId, cardId, sizeof(req.cardId) - 1);
    return xQueueSend(requestQueue, &req, 0) == pdTRUE;
}

bool submitRemote(uint8_t action) {
    if (!requestQueue) return false;
    Request req;
    req.remote = action;
    return xQueueSend(requestQueue, &req, 0) == pdTRUE;
}

bool poll(Result& out) {
    if (!resultQueue) return false;
    return xQueueReceive(resultQueue, &out, 0) == pdTRUE;
}

} // namespace ActionWorker
