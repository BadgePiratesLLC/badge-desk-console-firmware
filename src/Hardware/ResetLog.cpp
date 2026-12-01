#include "Hardware/ResetLog.h"
#include <Preferences.h>

namespace ResetLog {

namespace {
constexpr const char* kNamespace = "reset_log";
constexpr const char* kKeyCursor = "cur";
constexpr uint8_t kSlotCount = 5;

// "cur" always points at the slot the NEXT record() will overwrite, i.e.
// one past the most-recently-written slot.
uint8_t readCursor(Preferences& p) {
    return p.getUChar(kKeyCursor, 0) % kSlotCount;
}

String slotKey(uint8_t slot) {
    return String("r") + slot;
}

} // namespace

void begin() {
    // Nothing to precompute — historyText() reads NVS fresh on every call,
    // which is cheap and means it can never show a stale snapshot from
    // boot if something elsewhere also writes to this namespace.
}

void record(const char* reason) {
    Preferences p;
    if (!p.begin(kNamespace, false)) return;

    uint8_t slot = readCursor(p);
    char entry[96];
    snprintf(entry, sizeof(entry), "%s|%lu|%u|%u",
              reason ? reason : "unknown",
              (unsigned long)millis(),
              (unsigned)ESP.getFreeHeap(),
              (unsigned)ESP.getMinFreeHeap());
    p.putString(slotKey(slot).c_str(), entry);
    p.putUChar(kKeyCursor, (slot + 1) % kSlotCount);
    p.end();
}

String historyText() {
    Preferences p;
    if (!p.begin(kNamespace, true)) return String();

    uint8_t cursor = readCursor(p);
    String out;
    // Walk back from the slot just before the cursor (the most recently
    // written one) through all 5, oldest last.
    for (uint8_t i = 0; i < kSlotCount; i++) {
        uint8_t slot = (cursor + kSlotCount - 1 - i) % kSlotCount;
        String entry = p.getString(slotKey(slot).c_str(), "");
        if (entry.isEmpty()) continue;

        // entry is "reason|uptimeMs|freeHeap|minFreeHeap"
        int p1 = entry.indexOf('|');
        int p2 = entry.indexOf('|', p1 + 1);
        int p3 = entry.indexOf('|', p2 + 1);
        if (p1 < 0 || p2 < 0 || p3 < 0) continue;

        String reason = entry.substring(0, p1);
        String upMs = entry.substring(p1 + 1, p2);
        String freeHeap = entry.substring(p2 + 1, p3);
        String minHeap = entry.substring(p3 + 1);

        out += "  - ";
        out += reason;
        out += " (uptime ";
        out += String(upMs.toInt() / 1000);
        out += "s, heap ";
        out += freeHeap;
        out += "/";
        out += minHeap;
        out += " free/min)\n";
    }
    p.end();
    return out;
}

} // namespace ResetLog
