#include "Console/RoomRemoteCore.h"
#include <string.h>
#include <ctype.h>

namespace RoomRemoteCore {

namespace {

bool equalsIgnoreCase(const char* a, const char* b) {
    if (!a || !b) return false;
    while (*a && *b) {
        if (tolower((unsigned char)*a) != tolower((unsigned char)*b)) return false;
        a++; b++;
    }
    return *a == '\0' && *b == '\0';
}

void copyUpper(char* dst, size_t dstLen, const char* src) {
    size_t i = 0;
    for (; src && src[i] && i + 1 < dstLen; i++) dst[i] = (char)toupper((unsigned char)src[i]);
    dst[i] = '\0';
}

void copyStr(char* dst, size_t dstLen, const char* src) {
    if (!dstLen) return;
    if (!src) { dst[0] = '\0'; return; }
    strncpy(dst, src, dstLen - 1);
    dst[dstLen - 1] = '\0';
}

// The proven-method table (Nexus 616e65e8, Gilfoyle). EMPTY ON PURPOSE until
// his per-app button test has run on the real TV room stick: the test is
// waiting on Kevin at the TV (ADB debugging) and has produced no results.
// Add one row per app he proves, for example:
//   { "Netflix", Back10Method::Key, "<the key he proved>" },
//   { "Disney+", Back10Method::Unsupported, nullptr },
// Nothing else in the firmware changes.
const Back10Entry kBack10Table[] = {
    { nullptr, Back10Method::NotTested, nullptr }, // sentinel, keeps the array non-empty
};

} // namespace

const char* statusWord(Link link) {
    return link == Link::Ok ? "Connected" : "No connection";
}

const char* offlineHeadline(Link link) {
    return link == Link::NoWifi ? "No Wi-Fi" : "Can't reach Home Assistant";
}

const char* offlineSubline(Link) { return "Trying again"; }

Back10Entry back10EntryForApp(const char* appName) {
    if (appName && appName[0]) {
        for (const Back10Entry& e : kBack10Table) {
            if (e.app && equalsIgnoreCase(e.app, appName)) return e;
        }
    }
    return { appName, Back10Method::NotTested, nullptr };
}

Back10Look back10IdleLook(const char* appName) {
    switch (back10EntryForApp(appName).method) {
        case Back10Method::Unsupported: return Back10Look::NotInApp;
        case Back10Method::NotTested:   return Back10Look::NotTested;
        default:                        return Back10Look::Ready;
    }
}

int back10SeekWorked(int posBeforeS, int posAfterS, int elapsedS, bool playing) {
    if (posBeforeS < 0 || posAfterS < 0) return -1; // app reports no position
    int expectedIfIgnored = posBeforeS + (playing ? elapsedS : 0);
    return (expectedIfIgnored - posAfterS) >= 5 ? 1 : 0;
}

const char* lightName(int index) {
    static const char* const names[LIGHT_COUNT] = { "TV Lights", "TV Lamp", "Stairs" };
    return (index >= 0 && index < LIGHT_COUNT) ? names[index] : "";
}

NowPlayingText nowPlaying(const RemoteModel& m) {
    NowPlayingText t;
    memset(&t, 0, sizeof(t));

    if (m.link != Link::Ok) {
        // Offline: the strip says so in plain words. No stale title.
        t.offline = true;
        return t;
    }
    bool haveApp = m.app[0] != '\0';
    bool haveTitle = m.title[0] != '\0';
    if (m.play == Play::Idle || (!haveApp && !haveTitle)) {
        t.showClockView = true; // "Nothing playing": big clock and weather
        return t;
    }
    if (haveTitle) {
        copyUpper(t.appLine, sizeof(t.appLine), m.app);
        copyStr(t.titleLine, sizeof(t.titleLine), m.title);
    } else {
        // Empty title: the app name gets bigger and nothing says "unknown".
        copyStr(t.appLine, sizeof(t.appLine), m.app);
        t.bigAppOnly = true;
    }
    return t;
}

bool controlsDisabled(const RemoteModel& m) { return m.link != Link::Ok; }

bool playTileShowsPause(const RemoteModel& m) { return m.play == Play::Playing; }

bool transportVisible(const RemoteModel& m) {
    // Offline the three tiles stay on screen, dimmed and dashed (Kare's
    // "Home Assistant not answering" picture), they just do nothing.
    return m.link != Link::Ok || m.play != Play::Idle;
}

bool tapAllowed(const RemoteModel& m, Ctl c) {
    // The gear (Settings) and the page arrow are the console's own and work
    // with no network at all.
    if (c == Ctl::Gear || c == Ctl::Arrow) return true;
    if (controlsDisabled(m)) return false;
    switch (c) {
        case Ctl::Back10:
            return transportVisible(m) && m.back10 == Back10Look::Ready;
        case Ctl::PlayPause:
        case Ctl::Skip:
            return transportVisible(m);
        default:
            return true;
    }
}

bool isNightHour(int hour24, int startHour, int endHour) {
    if (startHour == endHour) return false;
    if (startHour < endHour) return hour24 >= startHour && hour24 < endHour;
    return hour24 >= startHour || hour24 < endHour; // wraps midnight
}

const char* homeScreenLabel(HomeScreen h) {
    return h == HomeScreen::TvRoom ? "TV Room remote" : "Classic tiles";
}

HomeScreen homeScreenFromStored(uint8_t stored, HomeScreen fallback) {
    if (stored == (uint8_t)HomeScreen::Classic) return HomeScreen::Classic;
    if (stored == (uint8_t)HomeScreen::TvRoom) return HomeScreen::TvRoom;
    return fallback; // anything else (blank/garbage flash): never guess
}

} // namespace RoomRemoteCore
