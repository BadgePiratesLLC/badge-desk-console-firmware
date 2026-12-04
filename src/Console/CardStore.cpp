#include "Console/CardStore.h"
#include <Arduino.h>
#include <Preferences.h>
#include <ArduinoJson.h>
#include <freertos/FreeRTOS.h>
#include <string.h>
#include <ctype.h>

namespace CardStore {

namespace {
constexpr const char* kNamespace = "cards_cfg";
constexpr const char* kKeyCards = "cards";

Card cards[MAX_CARDS];
size_t cardCount = 0;
uint32_t storeVersion = 0;

// Nexus 121bf49f (codex follow-up): set whenever save() fails, cleared
// only once a save() succeeds. Without this, a failed remove/clear left
// NVS stale, but the very next unchanged HA/feed poll would hit
// upsert()'s cardDataEqual() fast path and skip save() entirely —
// nothing would ever retry the write, so the deleted card stayed in
// flash and reappeared on reboot even after NVS space recovered.
bool persistDirty = false;

// Nexus de310768: upsert() used to only ever run on the UI task (every
// writer — UsageServer's POST /cards, HomeAssistantClient's snapshot/tap
// upserts — was the same single Arduino loopTask). Moving HA's network I/O
// to ActionWorker's own task means upsert() can now be called from two
// tasks at once; this guards the in-memory array mutation (not save() —
// never hold a critical section across flash I/O) against a torn write if
// both land in the same instant. at()/count() stay lock-free: they only
// ever read fixed-size, fixed-index slots (no realloc, no pointer
// invalidation), so the worst a race there can do is hand back one
// stale/half-written Card for a frame — cosmetic, self-correcting next
// tick, never a dangling pointer or an out-of-bounds read.
portMUX_TYPE storeLock = portMUX_INITIALIZER_UNLOCKED;

// Table-driven (string <-> CardIcon) in one place so adding an icon
// never means updating two switch statements that can drift apart.
struct IconEntry { const char* name; CardIcon icon; };
constexpr IconEntry kIconTable[] = {
    { "none", CardIcon::None },
    { "weather-sunny", CardIcon::WeatherSunny },
    { "football", CardIcon::Football },
    { "stock-up", CardIcon::StockUp },
    { "stock-down", CardIcon::StockDown },
    { "anthropic", CardIcon::Anthropic },
    { "openai", CardIcon::OpenAI },
    { "home", CardIcon::Home },
    { "lightbulb", CardIcon::Lightbulb },
    { "weather-cloudy", CardIcon::WeatherCloudy },
    { "weather-rain", CardIcon::WeatherRain },
    { "weather-snow", CardIcon::WeatherSnow },
    { "basketball", CardIcon::Basketball },
    { "baseball", CardIcon::Baseball },
    { "hockey", CardIcon::Hockey },
    { "clock", CardIcon::Clock },
};

void copyStr(char* dst, size_t dstLen, const char* src) {
    if (!src) { dst[0] = '\0'; return; }
    strncpy(dst, src, dstLen - 1);
    dst[dstLen - 1] = '\0';
}

// Serializes the whole set to NVS as one JSON blob. Reuses the
// Preferences mechanism WiFiProvisioning/BadgeRegistration already use
// for on-device persistence rather than inventing SPIFFS/SD storage —
// the card set is small (<=12 short cards), well inside NVS's practical
// string-value size.
//
// Nexus 121bf49f: Preferences::putString() returns 0 (and only logs via
// the framework's own log_e, nothing this module ever saw) on a failed
// nvs_set_str/nvs_commit — e.g. ESP_ERR_NVS_NOT_ENOUGH_SPACE, which this
// key is more likely to hit than most: every upsert() used to call this
// unconditionally, including HomeAssistantClient's/FeedClient's ~25s
// polls that usually change nothing but receivedAtMs. The in-memory store
// stayed correct either way, which is why a remove right after looked
// fine over the API — but a stale blob already sitting in NVS from a
// failed write earlier is exactly what reappears on the next boot. One
// retry absorbs a transient failure; the return value lets a caller like
// remove() at least log loudly instead of failing silently.
bool save() {
    JsonDocument doc;
    JsonArray arr = doc.to<JsonArray>();
    for (size_t i = 0; i < cardCount; i++) {
        JsonObject o = arr.add<JsonObject>();
        o["id"] = cards[i].id;
        o["title"] = cards[i].title;
        o["value"] = cards[i].value;
        o["unit"] = cards[i].unit;
        o["subtitle"] = cards[i].subtitle;
        o["editLabel"] = cards[i].editLabel;
        o["editValue"] = cards[i].editValue;
        o["state"] = cardStateToString(cards[i].state);
        o["type"] = cardTypeToString(cards[i].type);
        o["icon"] = cardIconToString(cards[i].icon);
        o["color"] = cards[i].color;
        JsonArray trend = o["trend"].to<JsonArray>();
        for (uint8_t t = 0; t < cards[i].trendCount; t++) trend.add(cards[i].trend[t]);
        o["updatedAt"] = cards[i].updatedAt;
        o["ttlSeconds"] = cards[i].ttlSeconds;
        o["order"] = cards[i].order;
        o["receivedAtMs"] = cards[i].receivedAtMs;
    }
    String out;
    serializeJson(doc, out);

    for (int attempt = 0; attempt < 2; attempt++) {
        Preferences prefs;
        if (!prefs.begin(kNamespace, false)) {
            Serial.printf("[cards] save attempt %d: NVS begin() failed\n", attempt + 1);
            continue;
        }
        size_t written = prefs.putString(kKeyCards, out);
        prefs.end();
        if (written == out.length()) return true;
        Serial.printf("[cards] save attempt %d: NVS putString wrote %u/%u bytes\n",
                      attempt + 1, (unsigned)written, (unsigned)out.length());
    }
    Serial.printf("[cards] save FAILED after retry - %u card(s) only held in memory, will not survive a reboot\n",
                  (unsigned)cardCount);
    return false;
}

// receivedAtMs is the one field begin() always throws away on reload (see
// its own comment below) and the one field every periodic resync bumps
// whether or not anything a user can see changed. Comparing everything
// else first means a resync that landed no real change skips the NVS
// write that would otherwise happen on every single poll, 24/7 — the
// biggest source of write pressure on this key, and (Nexus 121bf49f)
// exactly the kind of pressure that pushes a commit into
// ESP_ERR_NVS_NOT_ENOUGH_SPACE and silently drops a real change, like a
// remove, that lands right after.
bool cardDataEqual(const Card& a, const Card& b) {
    return strcmp(a.id, b.id) == 0 &&
           strcmp(a.title, b.title) == 0 &&
           strcmp(a.value, b.value) == 0 &&
           strcmp(a.unit, b.unit) == 0 &&
           strcmp(a.subtitle, b.subtitle) == 0 &&
           strcmp(a.editLabel, b.editLabel) == 0 &&
           strcmp(a.editValue, b.editValue) == 0 &&
           a.state == b.state &&
           a.type == b.type &&
           a.icon == b.icon &&
           a.color == b.color &&
           a.trendCount == b.trendCount &&
           memcmp(a.trend, b.trend, sizeof(float) * a.trendCount) == 0 &&
           a.updatedAt == b.updatedAt &&
           a.ttlSeconds == b.ttlSeconds &&
           a.order == b.order;
}
} // namespace

CardState cardStateFromString(const char* s) {
    if (!s) return CardState::Neutral;
    if (strcmp(s, "ok") == 0) return CardState::Ok;
    if (strcmp(s, "warn") == 0) return CardState::Warn;
    if (strcmp(s, "err") == 0) return CardState::Err;
    return CardState::Neutral;
}

CardType cardTypeFromString(const char* s) {
    if (s && strcmp(s, "button") == 0) return CardType::Button;
    return CardType::Info;
}

const char* cardStateToString(CardState s) {
    switch (s) {
        case CardState::Ok: return "ok";
        case CardState::Warn: return "warn";
        case CardState::Err: return "err";
        default: return "neutral";
    }
}

const char* cardTypeToString(CardType t) {
    return t == CardType::Button ? "button" : "info";
}

CardIcon cardIconFromString(const char* s) {
    if (!s) return CardIcon::None;
    for (const IconEntry& e : kIconTable) {
        if (strcmp(s, e.name) == 0) return e.icon;
    }
    return CardIcon::None; // unrecognized -> no icon, never a crash/garbage draw
}

const char* cardIconToString(CardIcon icon) {
    for (const IconEntry& e : kIconTable) {
        if (e.icon == icon) return e.name;
    }
    return "none";
}

uint32_t parseHexColor(const char* s) {
    if (!s || !*s) return COLOR_UNSET;
    if (*s == '#') s++;
    size_t len = strlen(s);
    if (len != 6) return COLOR_UNSET;
    for (size_t i = 0; i < len; i++) {
        if (!isxdigit((unsigned char)s[i])) return COLOR_UNSET;
    }
    return (uint32_t)strtoul(s, nullptr, 16);
}

void begin() {
    Preferences prefs;
    prefs.begin(kNamespace, true);
    String stored = prefs.getString(kKeyCards, "");
    prefs.end();
    if (stored.isEmpty()) return;

    JsonDocument doc;
    if (deserializeJson(doc, stored)) return; // corrupt/old-format blob — start empty, not crashed

    for (JsonObject o : doc.as<JsonArray>()) {
        if (cardCount >= MAX_CARDS) break;
        Card& c = cards[cardCount];
        copyStr(c.id, Card::ID_LEN, o["id"] | "");
        copyStr(c.title, Card::TITLE_LEN, o["title"] | "");
        copyStr(c.value, Card::VALUE_LEN, o["value"] | "");
        copyStr(c.unit, Card::UNIT_LEN, o["unit"] | "");
        copyStr(c.subtitle, Card::SUBTITLE_LEN, o["subtitle"] | "");
        copyStr(c.editLabel, Card::EDIT_LABEL_LEN, o["editLabel"] | "");
        copyStr(c.editValue, Card::EDIT_VALUE_LEN, o["editValue"] | "");
        c.state = cardStateFromString(o["state"] | "neutral");
        c.type = cardTypeFromString(o["type"] | "info");
        c.icon = cardIconFromString(o["icon"] | "none");
        c.color = o["color"] | COLOR_UNSET;
        uint8_t t = 0;
        for (JsonVariant v : o["trend"].as<JsonArray>()) {
            if (t >= Card::MAX_TREND) break;
            c.trend[t++] = v.as<float>();
        }
        c.trendCount = t;
        c.updatedAt = o["updatedAt"] | 0;
        c.ttlSeconds = o["ttlSeconds"] | 0;
        c.order = o["order"] | 0;
        // Reloaded across a reboot, so "received" is re-anchored to now —
        // millis() resets on boot and the old value is meaningless. This
        // makes a just-booted badge show restored cards as freshly aged
        // from boot time, not falsely "just updated".
        c.receivedAtMs = millis();
        cardCount++;
    }
}

// Picks the slot to reclaim when the store is full and a new id needs
// one: an already-expired card first (it's not showing anything useful
// anyway), else the least-recently-received card. Either way this is a
// single shared pool across every card source (host-pushed feeds, HA
// entities, usage meters) that persists across reboots via NVS, so without
// this a device that's accumulated MAX_CARDS of stale ids from past
// sessions would silently refuse every new card forever (Gilfoyle/Carla,
// Nexus 06dd5936: scene.office_accent_lights never landed because the
// store was already full of old cards).
size_t pickEvictionIndex() {
    uint32_t now = millis();
    size_t best = 0;
    bool bestExpired = isExpired(cards[0], now);
    for (size_t i = 1; i < cardCount; i++) {
        bool expired = isExpired(cards[i], now);
        if (expired && !bestExpired) {
            best = i;
            bestExpired = true;
            continue;
        }
        if (expired == bestExpired && cards[i].receivedAtMs < cards[best].receivedAtMs) {
            best = i;
        }
    }
    return best;
}

bool upsert(const Card& card) {
    bool evicted = false;
    char evictedId[Card::ID_LEN] = "";
    bool needsSave = true;

    portENTER_CRITICAL(&storeLock);
    bool replaced = false;
    for (size_t i = 0; i < cardCount; i++) {
        if (strcmp(cards[i].id, card.id) == 0) {
            needsSave = !cardDataEqual(cards[i], card);
            cards[i] = card;
            replaced = true;
            break;
        }
    }
    if (!replaced) {
        if (cardCount >= MAX_CARDS) {
            size_t victim = pickEvictionIndex();
            evicted = true;
            copyStr(evictedId, sizeof(evictedId), cards[victim].id);
            cards[victim] = card;
        } else {
            cards[cardCount++] = card;
        }
    }
    storeVersion++;
    portEXIT_CRITICAL(&storeLock);

    if (evicted) {
        Serial.printf("[cards] store full (%u/%u) - evicting id=%s to make room for id=%s\n",
                       (unsigned)MAX_CARDS, (unsigned)MAX_CARDS, evictedId, card.id);
    }
    if (needsSave || persistDirty) {
        if (save()) {
            persistDirty = false;
        } else {
            persistDirty = true;
            Serial.printf("[cards] upsert id=%s persist FAILED - in memory only, may revert on reboot\n", card.id);
        }
    }
    return true;
}

// Nexus 121bf49f: this array shift used to run outside storeLock while
// upsert() (callable from ActionWorker's task at the same time as this
// runs from the HTTP/UI task — see the top-of-file note on storeLock)
// held it for the equivalent mutation. A remove racing a concurrent
// upsert scan could hand it a torn cards[]/cardCount pair.
bool remove(const char* id) {
    if (!id) return false;
    bool found = false;
    portENTER_CRITICAL(&storeLock);
    for (size_t i = 0; i < cardCount; i++) {
        if (strcmp(cards[i].id, id) == 0) {
            for (size_t j = i; j + 1 < cardCount; j++) cards[j] = cards[j + 1];
            cardCount--;
            storeVersion++;
            found = true;
            break;
        }
    }
    portEXIT_CRITICAL(&storeLock);
    if (!found) return false;
    if (save()) {
        persistDirty = false;
    } else {
        persistDirty = true;
        Serial.printf("[cards] remove id=%s persist FAILED - may reappear after reboot\n", id);
    }
    return true;
}

// Nexus 4c522109 section C (factory reset). Drops every card, bumps
// version (so CardApp's grid redraws empty immediately) and persists the
// now-empty set — distinct from remove(), which only ever drops one.
void clear() {
    portENTER_CRITICAL(&storeLock);
    cardCount = 0;
    storeVersion++;
    portEXIT_CRITICAL(&storeLock);
    if (save()) {
        persistDirty = false;
    } else {
        persistDirty = true;
        Serial.printf("[cards] clear() persist FAILED - cards may reappear after reboot\n");
    }
}

size_t count() { return cardCount; }

const Card* at(size_t index) {
    if (index >= cardCount) return nullptr;
    return &cards[index];
}

uint32_t version() { return storeVersion; }

int indexOfId(const char* id) {
    if (!id) return -1;
    for (size_t i = 0; i < cardCount; i++) {
        if (strcmp(cards[i].id, id) == 0) return (int)i;
    }
    return -1;
}

bool isExpired(const Card& card, uint32_t nowMs) {
    if (card.ttlSeconds == 0) return false; // 0 = never ages
    return (nowMs - card.receivedAtMs) > (card.ttlSeconds * 1000UL);
}

uint32_t ageMinutes(const Card& card, uint32_t nowMs) {
    return (nowMs - card.receivedAtMs) / 60000UL;
}

} // namespace CardStore
