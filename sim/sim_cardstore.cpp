// Host-sim implementation of Console/CardStore.h's storage (Nexus 365ba2c6).
//
// The real src/Console/CardStore.cpp persists to NVS (Preferences.h, ESP-only)
// — this sim never needs persistence, only an in-memory slot array sim_main.cpp
// can seed with fixed test data before calling CardApp::onEnter(). The real
// include/Console/CardStore.h header is used unmodified; only this .cpp
// differs from the firmware build. See sim/README.md.
#include "Console/CardStore.h"
#include <string.h>

namespace CardStore {

namespace {
Card g_cards[MAX_CARDS];
size_t g_count = 0;
uint32_t g_version = 1;
} // namespace

void begin() {}

// sim-only test hook — not part of the real CardStore.h API, declared
// separately in sim_main.cpp so the firmware headers stay untouched.
void _simReset() {
    g_count = 0;
    g_version++;
}

bool upsert(const Card& card) {
    for (size_t i = 0; i < g_count; i++) {
        if (strcmp(g_cards[i].id, card.id) == 0) {
            g_cards[i] = card;
            g_version++;
            return true;
        }
    }
    if (g_count >= MAX_CARDS) return false;
    g_cards[g_count++] = card;
    g_version++;
    return true;
}

bool remove(const char* id) {
    if (!id) return false;
    for (size_t i = 0; i < g_count; i++) {
        if (strcmp(g_cards[i].id, id) == 0) {
            for (size_t j = i; j + 1 < g_count; j++) g_cards[j] = g_cards[j + 1];
            g_count--;
            g_version++;
            return true;
        }
    }
    return false;
}

// Nexus 4c522109: CardApp.cpp's factory-reset confirm calls the real
// CardStore::clear() — mirror it here so the sim link stays complete.
void clear() {
    g_count = 0;
    g_version++;
}

size_t count() { return g_count; }

const Card* at(size_t index) {
    if (index >= g_count) return nullptr;
    return &g_cards[index];
}

uint32_t version() { return g_version; }

int indexOfId(const char* id) {
    if (!id) return -1;
    for (size_t i = 0; i < g_count; i++) {
        if (strcmp(g_cards[i].id, id) == 0) return (int)i;
    }
    return -1;
}

bool isExpired(const Card& card, uint32_t nowMs) {
    if (card.ttlSeconds == 0) return false;
    return (nowMs - card.receivedAtMs) > (card.ttlSeconds * 1000u);
}

uint32_t ageMinutes(const Card& card, uint32_t nowMs) {
    return (nowMs - card.receivedAtMs) / 60000u;
}

CardState cardStateFromString(const char* s) {
    if (!s) return CardState::Neutral;
    if (strcmp(s, "ok") == 0) return CardState::Ok;
    if (strcmp(s, "warn") == 0) return CardState::Warn;
    if (strcmp(s, "err") == 0) return CardState::Err;
    return CardState::Neutral;
}

// Nexus ed8273ef: TwemojiIcons::lookup() keys off cardIconToString()'s wire
// string at render time (not just wire (de)serialization), so this stub
// needs the REAL name table, not a stand-in — a blank "" here silently
// made every Twemoji icon except the hand-cased Lightbulb invisible in the
// sim while looking identical to a passing build. Must stay byte-for-byte
// identical to the real table in ../src/Console/CardStore.cpp.
namespace {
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
} // namespace

CardIcon cardIconFromString(const char* s) {
    if (!s) return CardIcon::None;
    for (const IconEntry& e : kIconTable) {
        if (strcmp(s, e.name) == 0) return e.icon;
    }
    return CardIcon::None;
}

const char* cardIconToString(CardIcon icon) {
    for (const IconEntry& e : kIconTable) {
        if (e.icon == icon) return e.name;
    }
    return "none";
}
CardType cardTypeFromString(const char*) { return CardType::Info; }
uint32_t parseHexColor(const char*) { return COLOR_UNSET; }

} // namespace CardStore
