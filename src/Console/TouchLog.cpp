#include "Console/TouchLog.h"
#include "Console/UsageServer.h"
#include "Console/AuthToken.h"
#include "Console/CardStore.h"
#include <ArduinoJson.h>
#include <string.h>

namespace TouchLog {

namespace {

constexpr size_t CAPACITY = 30; // a few minutes of normal tapping, or one whole ghost-tap storm like Nexus 83151cc1's

struct Entry {
    uint32_t downMs = 0;
    uint32_t upMs = 0;
    uint32_t firstDrawMs = 0; // 0 = no repaint was ever observed between this down and its outcome
    int16_t downX = -1, downY = -1;
    int16_t upX = -1, upY = -1;
    int8_t tileSlot = -1; // 0..7, or -1 for the center tile/no tile
    char cardId[CardStore::Card::ID_LEN] = "";
    Outcome outcome = Outcome::Accepted;
    char haTarget[80] = ""; // filled in later by noteActionTarget(), once ActionWorker's result lands
};

Entry ring[CAPACITY];
size_t head = 0; // next slot recordOutcome() will write
size_t filled = 0;

// The in-flight press recordDown() most recently saw, consumed by the next
// recordOutcome() call. There is only ever one finger on this panel.
int16_t pendingDownX = -1, pendingDownY = -1;
uint32_t pendingDownMs = 0;
// Nexus b978dcc8: set by the first noteFirstDrawIfPending() call after
// pendingDownMs was armed - 0 means "no repaint observed yet for this
// press", same sentinel convention as Entry::firstDrawMs above.
uint32_t pendingFirstDrawMs = 0;

const char* outcomeStr(Outcome o) {
    switch (o) {
        case Outcome::Accepted:     return "accepted";
        case Outcome::Edge:         return "edge";
        case Outcome::TooShort:     return "too_short";
        case Outcome::Debounced:    return "debounced";
        case Outcome::GestureSwipe: return "gesture";
    }
    return "?";
}

void handleGet() {
    WebServer& server = UsageServer::httpServer();
    if (!AuthToken::requireValid(server)) return;

    JsonDocument doc;
    JsonArray arr = doc["entries"].to<JsonArray>();
    // Oldest-first, so a human reading top-to-bottom sees chronological
    // order instead of having to reverse it in their head.
    size_t start = (head + CAPACITY - filled) % CAPACITY;
    for (size_t i = 0; i < filled; i++) {
        const Entry& e = ring[(start + i) % CAPACITY];
        JsonObject o = arr.add<JsonObject>();
        o["downMs"] = e.downMs;
        o["upMs"] = e.upMs;
        o["holdMs"] = e.upMs >= e.downMs ? (e.upMs - e.downMs) : 0;
        // Nexus b978dcc8: touch-down to first observed repaint - the number
        // the ticket actually wants. 0/omitted "downToDrawMs" means no
        // repaint was seen between this down and its outcome (shouldn't
        // happen for an Accepted tap, since the PRESSED border alone
        // invalidates the tile - would mean the probe itself missed it).
        if (e.firstDrawMs != 0 && e.firstDrawMs >= e.downMs) {
            o["downToDrawMs"] = e.firstDrawMs - e.downMs;
        }
        o["downX"] = e.downX;
        o["downY"] = e.downY;
        o["upX"] = e.upX;
        o["upY"] = e.upY;
        o["tileSlot"] = e.tileSlot;
        o["cardId"] = e.cardId;
        o["outcome"] = outcomeStr(e.outcome);
        o["haTarget"] = e.haTarget;
    }
    doc["nowMs"] = millis();
    String out;
    serializeJson(doc, out);
    server.send(200, "application/json", out);
}

} // namespace

void begin() {
    UsageServer::httpServer().on("/touch-log", HTTP_GET, handleGet);
}

void recordDown(int16_t x, int16_t y) {
    pendingDownX = x;
    pendingDownY = y;
    pendingDownMs = millis();
    pendingFirstDrawMs = 0; // arm the probe fresh for this press
}

void recordOutcome(int16_t upX, int16_t upY, int8_t tileSlot, const char* cardId, Outcome outcome) {
    Entry& e = ring[head];
    e.downMs = pendingDownMs;
    e.upMs = millis();
    e.firstDrawMs = pendingFirstDrawMs;
    e.downX = pendingDownX;
    e.downY = pendingDownY;
    e.upX = upX;
    e.upY = upY;
    e.tileSlot = tileSlot;
    strncpy(e.cardId, cardId ? cardId : "", sizeof(e.cardId) - 1);
    e.cardId[sizeof(e.cardId) - 1] = '\0';
    e.outcome = outcome;
    e.haTarget[0] = '\0';

    head = (head + 1) % CAPACITY;
    if (filled < CAPACITY) filled++;
}

void noteFirstDrawIfPending() {
    if (pendingDownMs != 0 && pendingFirstDrawMs == 0) {
        pendingFirstDrawMs = millis();
    }
}

void noteActionTarget(const char* cardId, const char* target) {
    if (!cardId || !target) return;
    // Walk backward from the most recent entry - the common case is the
    // last Accepted entry for this card, since ActionWorker's result
    // normally lands within a few seconds of the tap that caused it.
    for (size_t i = 0; i < filled; i++) {
        size_t idx = (head + CAPACITY - 1 - i) % CAPACITY;
        Entry& e = ring[idx];
        if (e.outcome == Outcome::Accepted && e.haTarget[0] == '\0' && strcmp(e.cardId, cardId) == 0) {
            strncpy(e.haTarget, target, sizeof(e.haTarget) - 1);
            e.haTarget[sizeof(e.haTarget) - 1] = '\0';
            return;
        }
    }
}

} // namespace TouchLog
