#include "Hardware/ResetLog.h"
#include <Preferences.h>
#include <esp_system.h>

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

// Nexus b6e31c9b: RTC memory, not NVS — updated every loop() iteration by
// noteAlive(), so it survives whatever software reset is about to happen
// (panic, task watchdog, ESP.restart()) but doesn't need flash writes on
// every tick the way an NVS-backed version would. Resets to 0 on a real
// power cycle, which is harmless: recordIfAbnormalBoot() only trusts these
// values when esp_reset_reason() itself says this boot followed an
// abnormal reset, and a power cycle is never classified as one.
RTC_DATA_ATTR uint32_t s_lastAliveUptimeMs = 0;
RTC_DATA_ATTR uint32_t s_lastAliveFreeHeap = 0;
RTC_DATA_ATTR uint32_t s_lastAliveMinFreeHeap = 0;

// Nexus b6e31c9b follow-up: "what background op was in flight" — set by
// ActionScope's ctor/dtor, read back by recordIfAbnormalBoot(). Empty
// string = idle (no tagged scope was open). Fixed-size, not String: this
// gets written from ActionWorker's task on a hot-ish path (every feed/HA
// fetch) and RTC_DATA_ATTR globals can't be a heap-backed type anyway.
constexpr size_t kActionTagLen = 20;
RTC_DATA_ATTR char s_lastActionTag[kActionTagLen] = {0};

// Nexus b6e31c9b round 3: "which setup() checkpoint did we last pass" — set
// by markBootPhase() from named spots in setup() (plus "loop" once loop()
// itself starts), read back by recordIfAbnormalBoot(). Separate RTC slot
// from s_lastActionTag: that one is ActionWorker's task-of-record for
// background fetches, this one is the UI/setup task's own sequencing, and
// they can legitimately differ on which boot stage a panic interrupted.
constexpr size_t kPhaseLen = 20;
RTC_DATA_ATTR char s_lastBootPhase[kPhaseLen] = {0};

// entry format: "reason|uptimeMs|freeHeap|minFreeHeap|pc|actionTag|phase" —
// pc is 0 for every deliberate record() call site (there's no crash PC to
// give) and for panics until a follow-up wires up esp_core_dump/RTC
// backtrace capture (Nexus b6e31c9b asked for this; not done yet — see
// ota.cpp-style RTC_DATA_ATTR precedent this file already follows for the
// rest). actionTag/phase are empty for every deliberate record() call site
// (both are UI/setup-task concepts there, not interesting) and for panics
// until the crashing boot happened to have one open/set. All three trailing
// fields are optional on read so old-format entries already written to a
// badge's NVS before this change keep reading back fine.
void writeEntry(const char* reason, uint32_t upMs, uint32_t freeHeap, uint32_t minHeap,
                 uint32_t pc, const char* actionTag, const char* phase) {
    Preferences p;
    if (!p.begin(kNamespace, false)) return;

    uint8_t slot = readCursor(p);
    char entry[160];
    snprintf(entry, sizeof(entry), "%s|%lu|%u|%u|%lu|%s|%s",
              reason ? reason : "unknown",
              (unsigned long)upMs,
              (unsigned)freeHeap,
              (unsigned)minHeap,
              (unsigned long)pc,
              (actionTag && actionTag[0]) ? actionTag : "",
              (phase && phase[0]) ? phase : "");
    p.putString(slotKey(slot).c_str(), entry);
    p.putUChar(kKeyCursor, (slot + 1) % kSlotCount);
    p.end();
}

// Nexus 6c780ce2's otaBootLoopGuardTripped() (src/QA/ota.cpp) already
// treats these four reasons as "this boot ended itself abnormally" for its
// own OTA-retry-streak purposes; reuse the exact same classification here
// so the two don't quietly disagree about what counts as a panic.
bool isAbnormalResetReason(esp_reset_reason_t reason) {
    return reason == ESP_RST_PANIC || reason == ESP_RST_TASK_WDT ||
           reason == ESP_RST_INT_WDT || reason == ESP_RST_WDT;
}

const char* abnormalResetTag(esp_reset_reason_t reason) {
    switch (reason) {
        case ESP_RST_PANIC:    return "panic";
        case ESP_RST_TASK_WDT: return "panic-task-wdt";
        case ESP_RST_INT_WDT:  return "panic-int-wdt";
        case ESP_RST_WDT:      return "panic-wdt";
        default:               return "panic-unknown";
    }
}

// If this boot followed a panic/watchdog reset, the crashed code never
// got a chance to call record() on its way down — synthesize the entry
// here instead, from whatever noteAlive() last saw before it happened.
// Best-effort: if the crash happened before loop() ever called
// noteAlive() even once this power cycle (e.g. a panic during setup()
// itself, on two boots in a row with no intervening alive tick), these
// values are stale (from the PREVIOUS crash) rather than wrong — still
// far better than not recording the panic at all.
void recordIfAbnormalBoot() {
    esp_reset_reason_t reason = esp_reset_reason();
    if (!isAbnormalResetReason(reason)) return;

    writeEntry(abnormalResetTag(reason), s_lastAliveUptimeMs,
               s_lastAliveFreeHeap, s_lastAliveMinFreeHeap, 0, s_lastActionTag, s_lastBootPhase);
    // Clear so a second abnormal boot in a row (crash-on-boot loop, no
    // ActionScope ever opened / no later markBootPhase() call reached
    // before the next panic) doesn't keep reporting stale tags from the
    // crash before last.
    s_lastActionTag[0] = '\0';
    s_lastBootPhase[0] = '\0';
}

} // namespace

void begin() {
    // Nothing to precompute — historyText() reads NVS fresh on every call,
    // which is cheap and means it can never show a stale snapshot from
    // boot if something elsewhere also writes to this namespace.
    recordIfAbnormalBoot();
}

void record(const char* reason) {
    writeEntry(reason, millis(), ESP.getFreeHeap(), ESP.getMinFreeHeap(), 0, "", "");
}

void noteAlive() {
    s_lastAliveUptimeMs = millis();
    s_lastAliveFreeHeap = ESP.getFreeHeap();
    s_lastAliveMinFreeHeap = ESP.getMinFreeHeap();
}

ActionScope::ActionScope(const char* tag) {
    if (tag) {
        strncpy(s_lastActionTag, tag, kActionTagLen - 1);
        s_lastActionTag[kActionTagLen - 1] = '\0';
    } else {
        s_lastActionTag[0] = '\0';
    }
}

ActionScope::~ActionScope() {
    s_lastActionTag[0] = '\0';
}

void markBootPhase(const char* phase) {
    if (phase) {
        strncpy(s_lastBootPhase, phase, kPhaseLen - 1);
        s_lastBootPhase[kPhaseLen - 1] = '\0';
    } else {
        s_lastBootPhase[0] = '\0';
    }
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

        // entry is "reason|uptimeMs|freeHeap|minFreeHeap" (oldest badges),
        // "...|minFreeHeap|pc" (pc added for panics),
        // "...|minFreeHeap|pc|actionTag" (round 2), or
        // "...|minFreeHeap|pc|actionTag|phase" (this version). pc, actionTag
        // and phase are all optional on read so a badge's existing NVS
        // history doesn't break when it OTAs onto firmware that knows about
        // the newer field(s).
        int p1 = entry.indexOf('|');
        int p2 = entry.indexOf('|', p1 + 1);
        int p3 = entry.indexOf('|', p2 + 1);
        if (p1 < 0 || p2 < 0 || p3 < 0) continue;
        int p4 = entry.indexOf('|', p3 + 1);
        int p5 = (p4 < 0) ? -1 : entry.indexOf('|', p4 + 1);
        int p6 = (p5 < 0) ? -1 : entry.indexOf('|', p5 + 1);

        String reason = entry.substring(0, p1);
        String upMs = entry.substring(p1 + 1, p2);
        String freeHeap = entry.substring(p2 + 1, p3);
        String minHeap = (p4 < 0) ? entry.substring(p3 + 1) : entry.substring(p3 + 1, p4);
        uint32_t pc = (p4 < 0) ? 0 : (uint32_t)entry.substring(p4 + 1, (p5 < 0) ? entry.length() : p5).toInt();
        String actionTag = (p5 < 0) ? String() : entry.substring(p5 + 1, (p6 < 0) ? entry.length() : p6);
        String phase = (p6 < 0) ? String() : entry.substring(p6 + 1);

        out += "  - ";
        out += reason;
        out += " (uptime ";
        out += String(upMs.toInt() / 1000);
        out += "s, heap ";
        out += freeHeap;
        out += "/";
        out += minHeap;
        out += " free/min";
        if (pc != 0) {
            char pcBuf[16];
            snprintf(pcBuf, sizeof(pcBuf), ", pc 0x%08x", (unsigned)pc);
            out += pcBuf;
        }
        if (actionTag.length() > 0) {
            out += ", action ";
            out += actionTag;
        }
        if (phase.length() > 0) {
            out += ", phase ";
            out += phase;
        }
        out += ")\n";
    }
    p.end();
    return out;
}

} // namespace ResetLog
