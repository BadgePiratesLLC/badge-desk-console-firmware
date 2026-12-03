#include "Console/FeedClient.h"
#include "Console/UsageServer.h"
#include "Console/AuthToken.h"
#include "Hardware/ResetLog.h"
#include <Arduino.h>
#include <Preferences.h>
#include <ArduinoJson.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <string.h>
#include <ctype.h>

namespace FeedClient {

namespace {

constexpr const char* kNamespace = "feed_cfg";
constexpr const char* kKeyCfg = "cfg";

constexpr size_t MAX_STOCKS = 4;
constexpr size_t MAX_SPORTS = 4;

// Weather barely changes minute to minute; stocks are throttled further by
// buyer expectation, not just rate limits; sports is the one feed worth
// checking close to live during an actual game. None of these need to be
// faster than this — see FeedClient.h's "one TLS session at a time" note.
constexpr uint32_t WEATHER_POLL_INTERVAL_MS = 15UL * 60 * 1000;
constexpr uint32_t STOCK_POLL_INTERVAL_MS = 5UL * 60 * 1000;
constexpr uint32_t SPORTS_POLL_INTERVAL_MS = 60UL * 1000;

// Same margin convention as HomeAssistantClient's CARD_TTL_SECONDS vs
// SNAPSHOT_INTERVAL_MS: comfortably longer than the poll interval so a
// healthy feed that's merely between polls never flickers "stale".
constexpr uint32_t WEATHER_CARD_TTL_SECONDS = 30 * 60;
constexpr uint32_t STOCK_CARD_TTL_SECONDS = 10 * 60;
constexpr uint32_t SPORTS_CARD_TTL_SECONDS = 3 * 60;

// api.weather.gov requires a descriptive User-Agent identifying the
// application (not an API key — just their documented good-citizenship
// ask); ESPN/Yahoo don't require one but sending the same string costs
// nothing and matches badge-console-host's own plugins.
constexpr const char* kUserAgent = "BadgePiratesDeskConsole/1.0 (+https://github.com/BadgePiratesLLC)";

struct WeatherConfig {
    bool configured = false;
    double lat = 0;
    double lon = 0;
    char label[CardStore::Card::TITLE_LEN] = "";
    // Cached result of the points -> observationStations lookup so steady
    // state is one HTTPS call per poll, not three. Cleared (forcing
    // re-resolution) on reconfigure or a 404 from the stations endpoint.
    char stationId[12] = "";
    uint32_t nextPollMs = 0;
};

struct StockConfig {
    char ticker[12] = "";
    uint32_t nextPollMs = 0;
};

struct SportsConfig {
    char league[24] = ""; // ESPN sport path, e.g. "football/nfl"
    char team[12] = "";   // team abbreviation, e.g. "KC"
    uint32_t nextPollMs = 0;
};

WeatherConfig weatherCfg;
StockConfig stocks[MAX_STOCKS];
size_t stockCount = 0;
SportsConfig sportsList[MAX_SPORTS];
size_t sportsCount = 0;

void copyStr(char* dst, size_t dstLen, const char* src) {
    if (!src) { dst[0] = '\0'; return; }
    strncpy(dst, src, dstLen - 1);
    dst[dstLen - 1] = '\0';
}

const CardStore::Card* findCard(const char* id) {
    for (size_t i = 0; i < CardStore::count(); i++) {
        const CardStore::Card* c = CardStore::at(i);
        if (c && strcmp(c->id, id) == 0) return c;
    }
    return nullptr;
}

void saveConfig() {
    JsonDocument doc;
    doc["weather"]["configured"] = weatherCfg.configured;
    doc["weather"]["lat"] = weatherCfg.lat;
    doc["weather"]["lon"] = weatherCfg.lon;
    doc["weather"]["label"] = weatherCfg.label;
    JsonArray stockArr = doc["stocks"].to<JsonArray>();
    for (size_t i = 0; i < stockCount; i++) stockArr.add(stocks[i].ticker);
    JsonArray sportArr = doc["sports"].to<JsonArray>();
    for (size_t i = 0; i < sportsCount; i++) {
        JsonObject o = sportArr.add<JsonObject>();
        o["league"] = sportsList[i].league;
        o["team"] = sportsList[i].team;
    }
    String out;
    serializeJson(doc, out);

    Preferences prefs;
    prefs.begin(kNamespace, false);
    prefs.putString(kKeyCfg, out);
    prefs.end();
}

void loadConfig() {
    Preferences prefs;
    prefs.begin(kNamespace, true);
    String stored = prefs.getString(kKeyCfg, "");
    prefs.end();
    if (stored.isEmpty()) return;

    JsonDocument doc;
    if (deserializeJson(doc, stored)) return; // corrupt/old blob — start unconfigured, not crashed

    weatherCfg.configured = doc["weather"]["configured"] | false;
    weatherCfg.lat = doc["weather"]["lat"] | 0.0;
    weatherCfg.lon = doc["weather"]["lon"] | 0.0;
    copyStr(weatherCfg.label, sizeof(weatherCfg.label), doc["weather"]["label"] | "");
    weatherCfg.stationId[0] = '\0'; // re-resolve fresh every boot rather than persist a URL that may 404 later
    weatherCfg.nextPollMs = 0;

    stockCount = 0;
    for (JsonVariantConst v : doc["stocks"].as<JsonArrayConst>()) {
        if (stockCount >= MAX_STOCKS) break;
        copyStr(stocks[stockCount].ticker, sizeof(stocks[stockCount].ticker), v.as<const char*>());
        stocks[stockCount].nextPollMs = 0;
        stockCount++;
    }

    sportsCount = 0;
    for (JsonObjectConst o : doc["sports"].as<JsonArrayConst>()) {
        if (sportsCount >= MAX_SPORTS) break;
        copyStr(sportsList[sportsCount].league, sizeof(sportsList[sportsCount].league), o["league"] | "");
        copyStr(sportsList[sportsCount].team, sizeof(sportsList[sportsCount].team), o["team"] | "");
        sportsList[sportsCount].nextPollMs = 0;
        sportsCount++;
    }
}

// --- Weather (api.weather.gov) -------------------------------------------

// Extracts the trailing condition code from an NWS icon URL, e.g.
// ".../icons/land/day/ovc?size=medium" -> "ovc", ".../day/skc,40?..." ->
// "skc" — same parsing badge-console-host's weather.mjs does server-side
// (iconCodeFromUrl()), kept in sync on purpose.
void iconCodeFromUrl(const char* url, char* out, size_t outLen) {
    out[0] = '\0';
    if (!url || !url[0]) return;
    const char* q = strchr(url, '?');
    size_t len = q ? (size_t)(q - url) : strlen(url);
    const char* lastSlash = nullptr;
    for (size_t i = 0; i < len; i++) if (url[i] == '/') lastSlash = url + i;
    const char* seg = lastSlash ? lastSlash + 1 : url;
    size_t segLen = (size_t)((url + len) - seg);
    const char* comma = (const char*)memchr(seg, ',', segLen);
    if (comma) segLen = (size_t)(comma - seg);
    if (segLen >= outLen) segLen = outLen - 1;
    memcpy(out, seg, segLen);
    out[segLen] = '\0';
    for (size_t i = 0; i < segLen; i++) out[i] = (char)tolower((unsigned char)out[i]);
}

// Same condition-code -> icon mapping as weather.mjs's iconForObservation()
// (full set at https://api.weather.gov/icons) — kept here so a badge-direct
// reading looks identical to a host-pushed one.
CardStore::CardIcon weatherIconForCode(const char* code) {
    if (!code || !code[0]) return CardStore::CardIcon::WeatherCloudy;
    if (!strncmp(code, "snow", 4) || !strncmp(code, "sleet", 5) || !strncmp(code, "blizzard", 8) ||
        !strncmp(code, "rain_snow", 9) || !strncmp(code, "snow_sleet", 10) || !strncmp(code, "snow_fzra", 9)) {
        return CardStore::CardIcon::WeatherSnow;
    }
    if (!strncmp(code, "rain", 4) || !strncmp(code, "tsra", 4) || !strncmp(code, "fzra", 4)) {
        return CardStore::CardIcon::WeatherRain;
    }
    if (!strncmp(code, "skc", 3) || !strncmp(code, "few", 3)) {
        return CardStore::CardIcon::WeatherSunny;
    }
    return CardStore::CardIcon::WeatherCloudy; // sct/bkn/ovc/fog/haze/... — none of those are "clear"
}

// points -> observationStations -> first station id (e.g. "KMKC"), cached
// into weatherCfg.stationId so every poll after the first is one HTTPS
// call, not three. Two sequential TLS sessions here — each one's
// setReuse(false) (Nexus b6e31c9b) is what actually makes that true; HTTPClient
// would otherwise leave the first session's buffers allocated while the
// second one opens, since nothing here ever reuses either connection.
bool resolveWeatherStation() {
    ResetLog::ActionScope resetLogScope("feed:wx-station"); // Nexus b6e31c9b
    WiFiClientSecure client;
    client.setInsecure(); // public read-only feed — see FeedClient.h's setInsecure() boundary note
    HTTPClient http;
    char url[80];
    snprintf(url, sizeof(url), "https://api.weather.gov/points/%.4f,%.4f", weatherCfg.lat, weatherCfg.lon);
    if (!http.begin(client, url)) return false;
    http.addHeader("User-Agent", kUserAgent);
    http.setConnectTimeout(4000);
    http.setTimeout(4000);
    // Nexus b6e31c9b: HTTPClient::_reuse defaults to true, so end() below
    // would skip _client->stop() ("tcp keep open for reuse") and leave this
    // TLS session's mbedTLS buffers (~16-34KB) allocated for the rest of
    // this function — exactly while client2/http2 below opens a SECOND,
    // concurrent TLS session for the stations lookup. Nothing in this
    // function ever reuses the connection (client/http are never touched
    // again after this block), so the "kept open" session was pure waste,
    // held alive only by C++ scope, not by any real reuse. That one-time
    // double-session spike right after boot/reconfigure is what sets
    // ESP.getMinFreeHeap()'s permanent low-water mark — the 110KB (2.4.9)
    // -> 41-42KB (2.5.0+) drop this ticket opened on.
    http.setReuse(false);
    int code = http.GET();
    if (code != 200) {
        Serial.printf("[feed] weather points lookup -> HTTP %d\n", code);
        http.end();
        return false;
    }

    JsonDocument filter;
    filter["properties"]["observationStations"] = true;
    JsonDocument doc;
    DeserializationError err = deserializeJson(doc, http.getStream(), DeserializationOption::Filter(filter));
    http.end();
    if (err) {
        Serial.printf("[feed] weather points: bad json (%s)\n", err.c_str());
        return false;
    }
    const char* stationsUrl = doc["properties"]["observationStations"] | "";
    if (!stationsUrl[0]) return false;

    WiFiClientSecure client2;
    client2.setInsecure();
    HTTPClient http2;
    if (!http2.begin(client2, stationsUrl)) return false;
    http2.addHeader("User-Agent", kUserAgent);
    http2.setConnectTimeout(4000);
    http2.setTimeout(4000);
    http2.setReuse(false); // Nexus b6e31c9b: same reasoning as http.setReuse() above
    code = http2.GET();
    if (code != 200) {
        Serial.printf("[feed] weather stations lookup -> HTTP %d\n", code);
        http2.end();
        return false;
    }

    JsonDocument filter2;
    JsonArray featFilter = filter2["features"].to<JsonArray>();
    JsonObject featTemplate = featFilter.add<JsonObject>();
    featTemplate["id"] = true;
    JsonDocument doc2;
    err = deserializeJson(doc2, http2.getStream(), DeserializationOption::Filter(filter2));
    http2.end();
    if (err) {
        Serial.printf("[feed] weather stations: bad json (%s)\n", err.c_str());
        return false;
    }

    JsonArrayConst features = doc2["features"].as<JsonArrayConst>();
    if (features.size() == 0) return false;
    const char* idUrl = features[0]["id"] | "";
    const char* lastSlash = strrchr(idUrl, '/');
    const char* stationId = lastSlash ? lastSlash + 1 : idUrl;
    if (!stationId[0]) return false;
    copyStr(weatherCfg.stationId, sizeof(weatherCfg.stationId), stationId);
    return true;
}

bool fetchWeather() {
    if (!weatherCfg.configured) return false;
    if (!weatherCfg.stationId[0] && !resolveWeatherStation()) return false;

    // Nexus b6e31c9b: tags this task's RTC "what's running" slot for the
    // duration of the TLS+JSON fetch below (ActionWorker's task, not the
    // UI task) — see ResetLog::ActionScope's own comment for why.
    ResetLog::ActionScope resetLogScope("feed:weather");
    WiFiClientSecure client;
    client.setInsecure();
    HTTPClient http;
    char url[80];
    snprintf(url, sizeof(url), "https://api.weather.gov/stations/%s/observations/latest", weatherCfg.stationId);
    if (!http.begin(client, url)) return false;
    http.addHeader("User-Agent", kUserAgent);
    http.setConnectTimeout(4000);
    http.setTimeout(4000);
    http.setReuse(false); // Nexus b6e31c9b: this connection is never reused, see resolveWeatherStation()'s comment
    int code = http.GET();
    if (code != 200) {
        Serial.printf("[feed] weather observation -> HTTP %d\n", code);
        http.end();
        if (code == 404) weatherCfg.stationId[0] = '\0'; // re-resolve next cycle
        return false;
    }

    // NWS's observation payload carries a full forecast-office object graph
    // (geometry, elevation, every sensor reading) — filtered to the three
    // fields this tile actually uses keeps peak JSON DOM memory a few KB
    // regardless of that, same bounded-memory approach as (a)'s ESPN
    // mitigation.
    JsonDocument filter;
    filter["properties"]["temperature"]["value"] = true;
    filter["properties"]["textDescription"] = true;
    filter["properties"]["icon"] = true;
    JsonDocument doc;
    DeserializationError err = deserializeJson(doc, http.getStream(), DeserializationOption::Filter(filter));
    http.end();
    if (err) {
        Serial.printf("[feed] weather observation: bad json (%s)\n", err.c_str());
        return false;
    }

    JsonVariantConst tempC = doc["properties"]["temperature"]["value"];
    if (tempC.isNull()) {
        Serial.println("[feed] weather observation: no recent reading");
        return false;
    }
    double tempCVal = tempC.as<double>();
    int tempF = (int)(tempCVal * 9.0 / 5.0 + 32.0 + (tempCVal >= 0 ? 0.5 : -0.5));
    const char* desc = doc["properties"]["textDescription"] | "";
    const char* iconUrl = doc["properties"]["icon"] | "";

    char condCode[16];
    iconCodeFromUrl(iconUrl, condCode, sizeof(condCode));

    CardStore::Card c;
    copyStr(c.id, CardStore::Card::ID_LEN, "weather:home");
    copyStr(c.title, CardStore::Card::TITLE_LEN, weatherCfg.label[0] ? weatherCfg.label : "Weather");
    snprintf(c.value, CardStore::Card::VALUE_LEN, "%d", tempF);
    copyStr(c.unit, CardStore::Card::UNIT_LEN, "\xC2\xB0""F");
    copyStr(c.subtitle, CardStore::Card::SUBTITLE_LEN, desc);
    c.icon = weatherIconForCode(condCode);
    c.state = CardStore::CardState::Neutral;
    c.ttlSeconds = WEATHER_CARD_TTL_SECONDS;
    c.receivedAtMs = millis();
    if (!CardStore::upsert(c)) {
        Serial.println("[feed] weather upsert failed (unexpected - CardStore should evict)");
    }
    return true;
}

// --- Stocks (Yahoo v8 chart JSON) ----------------------------------------
//
// Stooq's CSV endpoint is the textbook "keyless stocks" source, but
// badge-console-host (Nexus c5941ef2) already confirmed live that it 404s
// behind a JS proof-of-work challenge from this network — coding against
// it here would just move that same failure onto hardware. Yahoo's
// unofficial v8 chart endpoint is the one actually verified working.

bool fetchStock(size_t idx) {
    StockConfig& s = stocks[idx];
    ResetLog::ActionScope resetLogScope("feed:stock"); // Nexus b6e31c9b
    WiFiClientSecure client;
    client.setInsecure();
    HTTPClient http;
    char url[96];
    snprintf(url, sizeof(url), "https://query1.finance.yahoo.com/v8/finance/chart/%s", s.ticker);
    if (!http.begin(client, url)) return false;
    http.addHeader("User-Agent", kUserAgent);
    http.setConnectTimeout(4000);
    http.setTimeout(4000);
    http.setReuse(false); // Nexus b6e31c9b: this connection is never reused, see resolveWeatherStation()'s comment
    int code = http.GET();
    if (code != 200) {
        Serial.printf("[feed] stock %s -> HTTP %d\n", s.ticker, code);
        http.end();
        return false;
    }

    // Yahoo's chart response includes a whole candle/indicator time series
    // alongside `meta` — filtered to just the three price fields this tile
    // needs, same bounded-memory approach as the other two feeds.
    JsonDocument filter;
    JsonArray resultArr = filter["chart"]["result"].to<JsonArray>();
    JsonObject resultTemplate = resultArr.add<JsonObject>();
    resultTemplate["meta"]["regularMarketPrice"] = true;
    resultTemplate["meta"]["previousClose"] = true;
    resultTemplate["meta"]["chartPreviousClose"] = true;
    JsonDocument doc;
    DeserializationError err = deserializeJson(doc, http.getStream(), DeserializationOption::Filter(filter));
    http.end();
    if (err) {
        Serial.printf("[feed] stock %s: bad json (%s)\n", s.ticker, err.c_str());
        return false;
    }

    JsonObjectConst meta = doc["chart"]["result"][0]["meta"];
    if (meta.isNull()) {
        Serial.printf("[feed] stock %s: no data\n", s.ticker);
        return false;
    }
    double price = meta["regularMarketPrice"] | 0.0;
    double prev = meta["previousClose"] | (meta["chartPreviousClose"] | 0.0);
    if (price == 0.0 || prev == 0.0) {
        Serial.printf("[feed] stock %s: unparsable price\n", s.ticker);
        return false;
    }

    double pct = ((price - prev) / prev) * 100.0;
    bool up = price >= prev;

    CardStore::Card c;
    char id[CardStore::Card::ID_LEN];
    snprintf(id, sizeof(id), "stock:%s", s.ticker);
    copyStr(c.id, CardStore::Card::ID_LEN, id);
    copyStr(c.title, CardStore::Card::TITLE_LEN, s.ticker);
    // Nexus 4ea60fad (mirrored from stocks.mjs's buildCard()): the
    // headline number is the day's percent move, not the raw price — price
    // is one tap away in the subtitle. Direction lives only in the icon.
    snprintf(c.value, CardStore::Card::VALUE_LEN, "%s%.1f%%", pct >= 0 ? "+" : "", pct);
    snprintf(c.subtitle, CardStore::Card::SUBTITLE_LEN, "$%.2f", price);
    c.icon = up ? CardStore::CardIcon::StockUp : CardStore::CardIcon::StockDown;
    // Nexus 3d4086d4 item 7: tile color now follows the day's direction
    // (mirrors stocks.mjs's buildCard()) instead of a fixed purple that
    // told you nothing the up/down triangle icon didn't already — green on
    // up, red on down.
    c.color = up ? 0x1E8A4Cu : 0xC0392Bu;
    c.state = CardStore::CardState::Ok;
    c.ttlSeconds = STOCK_CARD_TTL_SECONDS;
    c.receivedAtMs = millis();
    if (!CardStore::upsert(c)) {
        Serial.printf("[feed] stock %s upsert failed (unexpected - CardStore should evict)\n", s.ticker);
    }
    return true;
}

// --- Sports (ESPN per-team summary) --------------------------------------
//
// Deliberately the single-team endpoint
// (.../sports/<league>/teams/<team>), NOT the whole-league scoreboard the
// ticket's framing worried about (50-200KB) — one team's payload is
// already a fraction of that, so the filter below is defense in depth, not
// the primary size mitigation. Mirrors sports.mjs's poll() but skips its
// schedule-fallback lookup for a team with no next/live game (bye week,
// off-season): this shows "no upcoming game found" + season record
// instead of fetching the full schedule for the last final score. Noted on
// the ticket as a deliberate v1 simplification, not an oversight — the
// extra fetch is easy to add later behind the same one-TLS-session budget.

// ESPN's `score` field has shipped both as a plain number/string and as
// `{value, displayValue}` — accept either, same as sports.mjs's
// formatResult().
double scoreOf(JsonVariantConst v) {
    if (v.is<JsonObjectConst>()) return v["value"] | 0.0;
    return v | 0.0;
}

CardStore::CardIcon sportsIconFor(const char* league) {
    if (!league) return CardStore::CardIcon::Football;
    const char* slash = strchr(league, '/');
    size_t len = slash ? (size_t)(slash - league) : strlen(league);
    if (len == 10 && !strncmp(league, "basketball", 10)) return CardStore::CardIcon::Basketball;
    if (len == 8 && !strncmp(league, "baseball", 8)) return CardStore::CardIcon::Baseball;
    if (len == 6 && !strncmp(league, "hockey", 6)) return CardStore::CardIcon::Hockey;
    return CardStore::CardIcon::Football;
}

bool fetchSport(size_t idx) {
    SportsConfig& s = sportsList[idx];
    ResetLog::ActionScope resetLogScope("feed:sport"); // Nexus b6e31c9b
    WiFiClientSecure client;
    client.setInsecure();
    HTTPClient http;
    char url[128];
    snprintf(url, sizeof(url), "https://site.api.espn.com/apis/site/v2/sports/%s/teams/%s", s.league, s.team);
    if (!http.begin(client, url)) return false;
    http.addHeader("User-Agent", kUserAgent);
    http.setConnectTimeout(4000);
    http.setTimeout(4000);
    http.setReuse(false); // Nexus b6e31c9b: this connection is never reused, see resolveWeatherStation()'s comment
    int code = http.GET();
    if (code == 404 || code == 400) {
        Serial.printf("[feed] sports %s/%s: no such team/league\n", s.league, s.team);
        http.end();
        return false;
    }
    if (code != 200) {
        Serial.printf("[feed] sports %s/%s -> HTTP %d\n", s.league, s.team, code);
        http.end();
        return false;
    }

    JsonDocument filter;
    JsonObject teamFilter = filter["team"].to<JsonObject>();
    teamFilter["abbreviation"] = true;
    JsonArray recordFilter = teamFilter["record"]["items"].to<JsonArray>();
    JsonObject recordTemplate = recordFilter.add<JsonObject>();
    recordTemplate["type"] = true;
    recordTemplate["summary"] = true;
    JsonArray eventFilter = teamFilter["nextEvent"].to<JsonArray>();
    JsonObject eventTemplate = eventFilter.add<JsonObject>();
    JsonArray compFilter = eventTemplate["competitions"].to<JsonArray>();
    JsonObject compTemplate = compFilter.add<JsonObject>();
    compTemplate["status"]["type"]["state"] = true;
    compTemplate["status"]["type"]["shortDetail"] = true;
    compTemplate["status"]["period"] = true;
    JsonArray competitorsFilter = compTemplate["competitors"].to<JsonArray>();
    JsonObject competitorTemplate = competitorsFilter.add<JsonObject>();
    competitorTemplate["homeAway"] = true;
    competitorTemplate["score"] = true;
    competitorTemplate["team"]["abbreviation"] = true;

    JsonDocument doc;
    DeserializationError err = deserializeJson(doc, http.getStream(), DeserializationOption::Filter(filter));
    http.end();
    if (err) {
        Serial.printf("[feed] sports %s/%s: bad json (%s)\n", s.league, s.team, err.c_str());
        return false;
    }

    JsonObjectConst t = doc["team"];
    if (t.isNull()) {
        Serial.printf("[feed] sports %s/%s: no team data\n", s.league, s.team);
        return false;
    }
    const char* abbr = t["abbreviation"] | s.team;

    char record[16] = "-";
    for (JsonObjectConst item : t["record"]["items"].as<JsonArrayConst>()) {
        const char* type = item["type"] | "";
        if (!strcmp(type, "total")) {
            copyStr(record, sizeof(record), item["summary"] | "-");
            break;
        }
    }

    char title[CardStore::Card::TITLE_LEN];
    copyStr(title, sizeof(title), abbr);
    char value[CardStore::Card::VALUE_LEN] = "-";
    char subtitle[CardStore::Card::SUBTITLE_LEN];
    snprintf(subtitle, sizeof(subtitle), "no upcoming game found \xC2\xB7 %s", record);
    CardStore::CardState state = CardStore::CardState::Neutral;

    JsonArrayConst nextEvents = t["nextEvent"].as<JsonArrayConst>();
    if (nextEvents.size() > 0) {
        JsonObjectConst comp = nextEvents[0]["competitions"][0];
        if (!comp.isNull()) {
            JsonObjectConst statusType = comp["status"]["type"];
            const char* stateStr = statusType["state"] | "";
            JsonObjectConst home, away;
            for (JsonObjectConst c : comp["competitors"].as<JsonArrayConst>()) {
                const char* ha = c["homeAway"] | "";
                if (!strcmp(ha, "home")) home = c;
                else if (!strcmp(ha, "away")) away = c;
            }
            bool usIsHome = !home.isNull() && !strcmp(home["team"]["abbreviation"] | "", abbr);
            JsonObjectConst us = usIsHome ? home : away;
            JsonObjectConst opp = usIsHome ? away : home;
            double usScore = scoreOf(us["score"]);
            double oppScore = scoreOf(opp["score"]);
            const char* oppAbbr = opp["team"]["abbreviation"] | "?";
            const char* shortDetail = statusType["shortDetail"] | "";
            const char* awayAbbr = !away.isNull() ? (away["team"]["abbreviation"] | "?") : "?";
            const char* homeAbbr = !home.isNull() ? (home["team"]["abbreviation"] | "?") : "?";

            if (!strcmp(stateStr, "in")) {
                int period = comp["status"]["period"] | 0;
                snprintf(value, sizeof(value), "%d-%d", (int)usScore, (int)oppScore);
                if (period > 0) snprintf(title, sizeof(title), "%s Q%d", abbr, period);
                else snprintf(title, sizeof(title), "%s LIVE", abbr);
                snprintf(subtitle, sizeof(subtitle), "%s @ %s (%s)", awayAbbr, homeAbbr, shortDetail);
                state = CardStore::CardState::Ok;
            } else if (!strcmp(stateStr, "post")) {
                const char* letter = usScore > oppScore ? "W" : usScore < oppScore ? "L" : "T";
                snprintf(value, sizeof(value), "%s %d-%d", letter, (int)usScore, (int)oppScore);
                snprintf(subtitle, sizeof(subtitle), "Final vs %s \xC2\xB7 %s", oppAbbr, record);
                state = CardStore::CardState::Neutral;
            } else {
                copyStr(value, sizeof(value), record);
                snprintf(subtitle, sizeof(subtitle), "%s @ %s, %s \xC2\xB7 %s", awayAbbr, homeAbbr,
                         shortDetail[0] ? shortDetail : "scheduled", record);
                state = CardStore::CardState::Neutral;
            }
        }
    }

    CardStore::Card c;
    char id[CardStore::Card::ID_LEN];
    snprintf(id, sizeof(id), "sport:%s", s.team);
    copyStr(c.id, CardStore::Card::ID_LEN, id);
    copyStr(c.title, CardStore::Card::TITLE_LEN, title);
    copyStr(c.value, CardStore::Card::VALUE_LEN, value);
    copyStr(c.subtitle, CardStore::Card::SUBTITLE_LEN, subtitle);
    c.icon = sportsIconFor(s.league);
    c.state = state;
    c.ttlSeconds = SPORTS_CARD_TTL_SECONDS;
    c.receivedAtMs = millis();
    if (!CardStore::upsert(c)) {
        Serial.printf("[feed] sport %s upsert failed (unexpected - CardStore should evict)\n", s.team);
    }
    return true;
}

// --- Config + status HTTP routes -----------------------------------------
//
// Interim entry point, same reasoning as HomeAssistantClient's /ha-config:
// shaped like item 3's eventual config-page payload so that page can just
// replace "curl this" with "a form that POSTs this".

void handleFeedConfigPost() {
    WebServer& server = UsageServer::httpServer();
    if (server.method() != HTTP_POST) {
        server.send(405, "text/plain", "POST only");
        return;
    }
    // Same shared device token that gates /ha-config and /cards.
    if (!AuthToken::requireValid(server)) return;

    JsonDocument doc;
    DeserializationError err = deserializeJson(doc, server.arg("plain"));
    if (err) {
        server.send(400, "text/plain", "bad json");
        return;
    }

    JsonObjectConst w = doc["weather"];
    bool wConfigured = false;
    double wLat = 0, wLon = 0;
    char wLabel[CardStore::Card::TITLE_LEN] = "";
    if (!w.isNull()) {
        JsonVariantConst latV = w["lat"];
        JsonVariantConst lonV = w["lon"];
        if (!latV.isNull() && !lonV.isNull()) {
            wConfigured = true;
            wLat = latV.as<double>();
            wLon = lonV.as<double>();
            copyStr(wLabel, sizeof(wLabel), w["label"] | "");
        }
    }

    JsonArrayConst stocksIn = doc["stocks"].as<JsonArrayConst>();
    if (stocksIn.size() > MAX_STOCKS) {
        server.send(400, "text/plain", "too many stocks (max " + String((unsigned)MAX_STOCKS) + ")");
        return;
    }
    StockConfig newStocks[MAX_STOCKS];
    size_t newStockCount = 0;
    for (JsonVariantConst v : stocksIn) {
        const char* ticker = v.as<const char*>();
        if (!ticker || !ticker[0]) continue;
        // Reject rather than silently truncate — same convention as
        // handleHaConfigPost()'s entity-id check (Gilfoyle's 07bf457
        // review): a truncated ticker never matches a real symbol, so the
        // card would sit stale forever with no error visible anywhere.
        if (strlen(ticker) >= sizeof(newStocks[0].ticker)) {
            server.send(400, "text/plain",
                        "ticker too long (max " + String((unsigned)sizeof(newStocks[0].ticker) - 1) + "): " + ticker);
            return;
        }
        copyStr(newStocks[newStockCount].ticker, sizeof(newStocks[newStockCount].ticker), ticker);
        for (char* p = newStocks[newStockCount].ticker; *p; p++) *p = (char)toupper((unsigned char)*p);
        newStocks[newStockCount].nextPollMs = 0;
        newStockCount++;
    }

    JsonArrayConst sportsIn = doc["sports"].as<JsonArrayConst>();
    if (sportsIn.size() > MAX_SPORTS) {
        server.send(400, "text/plain", "too many sports (max " + String((unsigned)MAX_SPORTS) + ")");
        return;
    }
    SportsConfig newSports[MAX_SPORTS];
    size_t newSportsCount = 0;
    for (JsonObjectConst o : sportsIn) {
        const char* league = o["league"] | "";
        const char* team = o["team"] | "";
        if (!league[0] || !team[0]) continue;
        if (strlen(league) >= sizeof(newSports[0].league)) {
            server.send(400, "text/plain",
                        "league too long (max " + String((unsigned)sizeof(newSports[0].league) - 1) + "): " + league);
            return;
        }
        if (strlen(team) >= sizeof(newSports[0].team)) {
            server.send(400, "text/plain",
                        "team too long (max " + String((unsigned)sizeof(newSports[0].team) - 1) + "): " + team);
            return;
        }
        copyStr(newSports[newSportsCount].league, sizeof(newSports[newSportsCount].league), league);
        copyStr(newSports[newSportsCount].team, sizeof(newSports[newSportsCount].team), team);
        newSports[newSportsCount].nextPollMs = 0;
        newSportsCount++;
    }

    weatherCfg.configured = wConfigured;
    weatherCfg.lat = wLat;
    weatherCfg.lon = wLon;
    copyStr(weatherCfg.label, sizeof(weatherCfg.label), wLabel);
    weatherCfg.stationId[0] = '\0'; // new/changed location — force re-resolution
    weatherCfg.nextPollMs = millis();

    stockCount = newStockCount;
    for (size_t i = 0; i < newStockCount; i++) stocks[i] = newStocks[i];

    sportsCount = newSportsCount;
    for (size_t i = 0; i < newSportsCount; i++) sportsList[i] = newSports[i];

    saveConfig();
    server.send(200, "text/plain", "ok");
}

// Read/verification path, same reasoning as handleHaStatusGet(): reports
// what CardStore actually holds, not this module's own idea of state, so a
// stale upsert is visible here without serial access.
void handleFeedStatusGet() {
    WebServer& server = UsageServer::httpServer();
    if (!AuthToken::requireValid(server)) return;

    JsonDocument doc;
    uint32_t now = millis();

    doc["weather"]["configured"] = weatherCfg.configured;
    if (weatherCfg.configured) {
        const CardStore::Card* c = findCard("weather:home");
        if (c) {
            doc["weather"]["value"] = c->value;
            doc["weather"]["unit"] = c->unit;
            doc["weather"]["subtitle"] = c->subtitle;
            doc["weather"]["receivedAgoMs"] = now - c->receivedAtMs;
        } else {
            doc["weather"]["state"] = "unknown";
        }
    }

    JsonArray stockArr = doc["stocks"].to<JsonArray>();
    for (size_t i = 0; i < stockCount; i++) {
        JsonObject o = stockArr.add<JsonObject>();
        o["ticker"] = stocks[i].ticker;
        char id[CardStore::Card::ID_LEN];
        snprintf(id, sizeof(id), "stock:%s", stocks[i].ticker);
        const CardStore::Card* c = findCard(id);
        if (c) {
            o["value"] = c->value;
            o["subtitle"] = c->subtitle;
            o["receivedAgoMs"] = now - c->receivedAtMs;
        } else {
            o["state"] = "unknown";
        }
    }

    JsonArray sportArr = doc["sports"].to<JsonArray>();
    for (size_t i = 0; i < sportsCount; i++) {
        JsonObject o = sportArr.add<JsonObject>();
        o["league"] = sportsList[i].league;
        o["team"] = sportsList[i].team;
        char id[CardStore::Card::ID_LEN];
        snprintf(id, sizeof(id), "sport:%s", sportsList[i].team);
        const CardStore::Card* c = findCard(id);
        if (c) {
            o["value"] = c->value;
            o["subtitle"] = c->subtitle;
            o["receivedAgoMs"] = now - c->receivedAtMs;
        } else {
            o["state"] = "unknown";
        }
    }

    // Same blind-spot fix as /ha-status (Carla's 06dd5936 QA FAIL on
    // v2.3.4): CardStore is one shared pool across every card source, so
    // surface the numbers that would catch a full-store silent drop here
    // too, not just on the HA path.
    doc["cardStore"]["count"] = CardStore::count();
    doc["cardStore"]["max"] = CardStore::MAX_CARDS;
    doc["cardStore"]["free"] = CardStore::MAX_CARDS - CardStore::count();

    String out;
    serializeJson(doc, out);
    server.send(200, "application/json", out);
}

} // namespace

void begin() {
    loadConfig();
    UsageServer::httpServer().on("/feed-config", HTTP_POST, handleFeedConfigPost);
    UsageServer::httpServer().on("/feed-status", HTTP_GET, handleFeedStatusGet);
}

// Services at most one due feed per call — see the header's "one TLS
// session at a time" note. Weather is checked first only because it's a
// single singleton slot; there is no priority intent beyond that, each
// feed type just advances its own nextPollMs independently.
void loop() {
    uint32_t now = millis();

    if (weatherCfg.configured && now >= weatherCfg.nextPollMs) {
        weatherCfg.nextPollMs = now + WEATHER_POLL_INTERVAL_MS;
        fetchWeather();
        return;
    }
    for (size_t i = 0; i < stockCount; i++) {
        if (now >= stocks[i].nextPollMs) {
            stocks[i].nextPollMs = now + STOCK_POLL_INTERVAL_MS;
            fetchStock(i);
            return;
        }
    }
    for (size_t i = 0; i < sportsCount; i++) {
        if (now >= sportsList[i].nextPollMs) {
            sportsList[i].nextPollMs = now + SPORTS_POLL_INTERVAL_MS;
            fetchSport(i);
            return;
        }
    }
}

bool anyConfigured() { return weatherCfg.configured || stockCount > 0 || sportsCount > 0; }

// Nexus 4c522109 section C: factory reset. Without this, a reset badge
// came back up still polling the previous owner's weather location, stock
// tickers, and sports teams — begin() reloads "feed_cfg" from NVS at boot
// regardless of what else factory reset just wiped.
void clearPersisted() {
    Preferences prefs;
    prefs.begin(kNamespace, false);
    prefs.clear();
    prefs.end();

    weatherCfg = WeatherConfig();
    stockCount = 0;
    sportsCount = 0;
}

} // namespace FeedClient
