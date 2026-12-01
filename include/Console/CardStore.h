#pragma once
#include <stdint.h>
#include <stddef.h>

// Generic card storage for the desk console's "dumb renderer" model
// (Nexus 7c9c1a15, badge-console-card-schema).
//
// The host owns all feed-specific logic (token usage, stocks, scores,
// whatever) and pushes small generic cards over HTTP. The badge's job is
// only to store the latest card per id and render it — it must never
// parse a feed-specific field again the way UsageServer historically
// parsed pctOfLimit/burnRatePerDay/etc. If a card needs a field this
// schema doesn't have, that's a host-side rendering decision (fold it
// into title/value/subtitle), not a reason to extend this struct.
//
// Deliberate exception (Nexus 06dd5936 STEP 2, the standalone rescope):
// HomeAssistantClient and FeedClient parse their own feed-specific JSON
// and call CardStore::upsert() directly, because the whole point of that
// rescope is that there is no host guaranteed to be running. The "dumb
// renderer" rule above still holds for the host-mediated path; it just
// isn't the only path into this store anymore.
//
// See docs/CardSchema.md for the wire format this mirrors.
namespace CardStore {

enum class CardState : uint8_t { Neutral, Ok, Warn, Err };

CardState cardStateFromString(const char* s);
const char* cardStateToString(CardState s);

// Nexus 4ea60fad (desk console tile grid): one value per v1 feed shape, not
// a generic icon library; add another only when an actual feed needs it,
// same philosophy as the rest of this schema (CardSchema.md's "fold it into
// title/value/subtitle" rule). Nexus 7175f3fc: weather used to be the one
// feed that could end up with no icon at all (only WeatherSunny existed, so
// any non-clear reading drew nothing) — WeatherCloudy/Rain/Snow close that
// gap so the weather tile always has *an* icon, matching every other tile.
// Nexus ed8273ef: Basketball/Baseball/Hockey/Clock added for Jared's "match
// the mockup icon set" spec. Most of these icons now render as full-colour
// Twemoji bitmaps (TwemojiIcons.h) rather than the CardIcons.h vector set —
// see TwemojiIcons.cpp's lookup() for which ones still fall back to vector
// (Anthropic/OpenAI letter badges, out of ed8273ef's scope).
enum class CardIcon : uint8_t {
    None, WeatherSunny, Football, StockUp, StockDown, Anthropic, OpenAI, Home, Lightbulb,
    WeatherCloudy, WeatherRain, WeatherSnow, Basketball, Baseball, Hockey, Clock
};

CardIcon cardIconFromString(const char* s);
const char* cardIconToString(CardIcon icon);

// 0xFFFFFFFF ("unset") falls back to the neutral card-surface color at
// render time (CardApp.cpp's colorForTile()) — distinct from 0x000000,
// which is a legitimate (if unlikely) host-chosen black tile.
constexpr uint32_t COLOR_UNSET = 0xFFFFFFFFu;

// Parses "#RRGGBB" or "RRGGBB"; returns COLOR_UNSET for anything else
// (missing field, malformed string).
uint32_t parseHexColor(const char* s);

// Info (default): passive display, tap drills into the detail view only.
// Button (Nexus 7c9c1a15 HA-plugin addition): detail view adds a tappable
// action control that reports the tap back to whichever host last pushed
// cards here (see ActionClient.h) — the badge still never calls a
// provider API itself, it just tells the host "this one got tapped."
enum class CardType : uint8_t { Info, Button };

CardType cardTypeFromString(const char* s);
const char* cardTypeToString(CardType t);

struct Card {
    // Nexus 06dd5936 STEP 2 item 1: bumped 24->40 so an HA entity_id (e.g.
    // "binary_sensor.front_door_contact", 33 chars) fits whole — HA-direct
    // cards use the bare entity_id as their card id (see
    // HomeAssistantClient.cpp), and silently truncating two different
    // long entity_ids down to the same 24-char prefix would collide them
    // in this store. Purely a capacity increase: existing short/host-
    // pushed ids are unaffected, and NVS-persisted JSON has no fixed
    // width of its own to migrate.
    // Bumped again 40->64 (Gilfoyle's pre-flash review of 07bf457): HA
    // allows entity_ids up to 255 chars and Kevin's own install already
    // has one at 51 ("sensor.dad_s_office_apollo_office_sen55_temperature")
    // — 40 silently truncated it, which collides exactly the way this
    // comment already warned about. handleHaConfigPost() now also rejects
    // (400) any id that still doesn't fit, instead of truncating again.
    static constexpr uint8_t ID_LEN = 64;
    static constexpr uint8_t TITLE_LEN = 32;
    static constexpr uint8_t VALUE_LEN = 16;
    static constexpr uint8_t UNIT_LEN = 8;
    static constexpr uint8_t SUBTITLE_LEN = 40;
    static constexpr uint8_t MAX_TREND = 8;
    // Nexus 281ee5a2 slice 2 (layout editor, edit-in-place): a plugin that
    // wants its card's primary value editable from the badge-served layout
    // page sets both of these. editLabel is what the edit panel shows above
    // the text field (e.g. "Symbol", "Team"); editValue is the raw,
    // round-trippable value prefilled into it (e.g. "AAPL") — distinct from
    // `value` above, which is the formatted display number (e.g. "+1.2%").
    // Both empty/absent means that card's edit panel offers color + delete
    // only, no value field — the badge never guesses a label from the id.
    static constexpr uint8_t EDIT_LABEL_LEN = 24;
    static constexpr uint8_t EDIT_VALUE_LEN = 48;

    char id[ID_LEN] = "";
    char title[TITLE_LEN] = "";
    char value[VALUE_LEN] = "";
    char unit[UNIT_LEN] = "";
    char subtitle[SUBTITLE_LEN] = "";
    char editLabel[EDIT_LABEL_LEN] = "";
    char editValue[EDIT_VALUE_LEN] = "";
    CardState state = CardState::Neutral;
    CardType type = CardType::Info;
    CardIcon icon = CardIcon::None;
    uint32_t color = COLOR_UNSET; // tile background — see COLOR_UNSET
    float trend[MAX_TREND] = {};
    uint8_t trendCount = 0;

    uint32_t updatedAt = 0;   // host-reported timestamp, informational only — see .cpp note
    uint32_t ttlSeconds = 0;  // 0 = never ages
    int16_t order = 0;

    // Local receipt clock, NOT updatedAt. desk_console never syncs NTP
    // (see src/QA/ntp_sync.cpp, which the desk_console build doesn't
    // link), so the only clock this firmware can trust for "how long ago
    // did I hear from the host" is its own millis() at receipt — the same
    // approach TokenMeterApp's STALE_AFTER_MS already used.
    uint32_t receivedAtMs = 0;
};

constexpr size_t MAX_CARDS = 12;

// Loads any persisted cards from NVS. Call once during setup(), before
// the HTTP server starts accepting /cards or /usage POSTs.
void begin();

// Inserts a new card or replaces the existing one with the same id.
// Returns false only if the store is full (MAX_CARDS) and id is new.
// Persists to NVS on success.
bool upsert(const Card& card);

// Nexus 281ee5a2 slice 2: drops the card with this id (compacting the
// array — index order shifts for anything after it). Returns false if no
// card has that id. Persists to NVS on success, same as upsert().
bool remove(const char* id);

// Nexus 4c522109 section C (factory reset): drops every card at once.
void clear();

size_t count();

// Index is insertion/replacement order, not the `order` field — sort by
// `order` at render time if display order matters (CardApp does this).
const Card* at(size_t index);

// Returns the current index of the card with this id, or -1 if no such
// card exists. upsert()/remove() can evict, replace or compact any slot,
// so a caller that holds onto an index across a version() change (e.g. a
// detail view showing one card) must re-resolve it by id rather than
// trust the old index still names the same card.
int indexOfId(const char* id);

// Bumped on every successful upsert; cheap way for a renderer to know
// "did the card set change since I last drew it" without diffing.
uint32_t version();

bool isExpired(const Card& card, uint32_t nowMs);
uint32_t ageMinutes(const Card& card, uint32_t nowMs);

} // namespace CardStore
