// Host-side unit tests for Console/RoomRemoteCore (Nexus 3844dcbc).
// Build and run (one line):
//   g++ -std=c++17 -I include -o /tmp/room_remote_core_test test/room_remote_core_test.cpp src/Console/RoomRemoteCore.cpp
#include "Console/RoomRemoteCore.h"
#include <cstdio>
#include <cstring>
#include <initializer_list>

using namespace RoomRemoteCore;

static int failures = 0;
static void check(bool cond, const char* label) {
    if (!cond) { std::fprintf(stderr, "FAIL: %s\n", label); failures++; }
    else std::printf("ok: %s\n", label);
}

static RemoteModel playing(const char* app, const char* title) {
    RemoteModel m;
    m.play = Play::Playing;
    std::strncpy(m.app, app, sizeof(m.app) - 1);
    std::strncpy(m.title, title, sizeof(m.title) - 1);
    return m;
}

int main() {
    // Status word (Jared 12-30 17:32): follows Wi-Fi and HA only, never "Waiting".
    check(!std::strcmp(statusWord(Link::Ok), "Connected"), "status Ok = Connected");
    check(!std::strcmp(statusWord(Link::NoHa), "No connection"), "status NoHa = No connection");
    check(!std::strcmp(statusWord(Link::NoWifi), "No connection"), "status NoWifi = No connection");
    for (Link l : { Link::Ok, Link::NoWifi, Link::NoHa })
        check(std::strstr(statusWord(l), "Waiting") == nullptr, "status never says Waiting");
    check(!std::strcmp(offlineHeadline(Link::NoHa), "Can't reach Home Assistant"), "offline headline HA");
    check(!std::strcmp(offlineHeadline(Link::NoWifi), "No Wi-Fi"), "offline headline wifi");

    // Now-playing rules.
    { RemoteModel m = playing("Netflix", "The Last of Us");
      NowPlayingText t = nowPlaying(m);
      check(!t.showClockView && !t.offline && !t.bigAppOnly, "title: normal strip");
      check(!std::strcmp(t.appLine, "NETFLIX"), "title: app upper-cased");
      check(!std::strcmp(t.titleLine, "The Last of Us"), "title: kept as is"); }
    { RemoteModel m = playing("YouTube", "");
      NowPlayingText t = nowPlaying(m);
      check(t.bigAppOnly, "no title: app name goes big");
      check(!std::strcmp(t.appLine, "YouTube"), "no title: app name not shouted");
      check(t.titleLine[0] == '\0', "no title: no title line");
      check(std::strstr(t.appLine, "nknown") == nullptr, "no title: never says unknown"); }
    { RemoteModel m; NowPlayingText t = nowPlaying(m);
      check(t.showClockView, "idle: clock view");
      check(!transportVisible(m), "idle: Back10/Play/Skip hidden"); }
    { RemoteModel m = playing("Netflix", "x"); m.app[0] = 0; m.title[0] = 0;
      check(nowPlaying(m).showClockView, "no app and no title: clock view"); }
    { RemoteModel m = playing("Netflix", "x"); m.link = Link::NoHa;
      NowPlayingText t = nowPlaying(m);
      check(t.offline, "offline: headline strip, no stale title");
      check(controlsDisabled(m), "offline: controls disabled");
      check(transportVisible(m), "offline: transport tiles stay, dimmed");
      check(!tapAllowed(m, Ctl::PlayPause), "offline: Play/Pause tap does nothing");
      check(!tapAllowed(m, Ctl::VolUp), "offline: Vol+ tap does nothing");
      check(!tapAllowed(m, Ctl::Light0), "offline: light tap does nothing");
      check(tapAllowed(m, Ctl::Gear), "offline: gear still opens Settings");
      check(tapAllowed(m, Ctl::Arrow), "offline: page arrow still works"); }

    // Play/Pause shows what it will do.
    { RemoteModel m = playing("Netflix", "x");
      check(playTileShowsPause(m), "playing: tile shows Pause");
      m.play = Play::Paused;
      check(!playTileShowsPause(m), "paused: tile shows Play");
      check(transportVisible(m), "paused: transport visible"); }

    // Back 10: table empty until Gilfoyle's test lands, so nothing is guessed.
    check(back10IdleLook("Netflix") == Back10Look::NotTested, "back10: untested app is NotTested");
    check(back10IdleLook("") == Back10Look::NotTested, "back10: no app is NotTested");
    check(back10EntryForApp("Netflix").method == Back10Method::NotTested, "back10: no method invented");
    { RemoteModel m = playing("Netflix", "x"); m.back10 = Back10Look::NotTested;
      check(!tapAllowed(m, Ctl::Back10), "back10 NotTested: tap sends nothing");
      m.back10 = Back10Look::NotInApp;
      check(!tapAllowed(m, Ctl::Back10), "back10 NotInApp: tap sends nothing");
      m.back10 = Back10Look::Ready;
      check(tapAllowed(m, Ctl::Back10), "back10 Ready: tap allowed");
      m.back10 = Back10Look::Waiting;
      check(!tapAllowed(m, Ctl::Back10), "back10 Waiting: second tap ignored"); }

    // Seek verification: only claims what the TV did.
    check(back10SeekWorked(100, 92, 2, true) == 1, "seek: moved back ~10 s while playing = worked");
    check(back10SeekWorked(100, 102, 2, true) == 0, "seek: kept playing forward = did not work");
    check(back10SeekWorked(100, 100, 0, false) == 0, "seek: paused, no move = did not work");
    check(back10SeekWorked(100, 90, 0, false) == 1, "seek: paused, moved back = worked");
    check(back10SeekWorked(-1, 90, 2, true) == -1, "seek: no position before = cannot tell");
    check(back10SeekWorked(100, -1, 2, true) == -1, "seek: no position after = cannot tell");

    // Light names are fixed (Kare's picture).
    check(!std::strcmp(lightName(0), "TV Lights"), "light 0 name");
    check(!std::strcmp(lightName(1), "TV Lamp"), "light 1 name");
    check(!std::strcmp(lightName(2), "Stairs"), "light 2 name");

    // Night schedule: 10 PM to 6 AM, wraps midnight.
    check(isNightHour(22), "night: 22 is night");
    check(isNightHour(23), "night: 23 is night");
    check(isNightHour(0), "night: 0 is night");
    check(isNightHour(5), "night: 5 is night");
    check(!isNightHour(6), "night: 6 is day");
    check(!isNightHour(21), "night: 21 is day");
    check(!isNightHour(12), "night: noon is day");
    check(!isNightHour(3, 8, 8), "night: empty window never night");

    // Home screen choice: a blank or garbage stored value never guesses.
    check(homeScreenFromStored(0xFF, HomeScreen::Classic) == HomeScreen::Classic, "home: blank = fallback Classic");
    check(homeScreenFromStored(1, HomeScreen::Classic) == HomeScreen::TvRoom, "home: stored 1 = TV Room");
    check(homeScreenFromStored(0, HomeScreen::TvRoom) == HomeScreen::Classic, "home: stored 0 = Classic");
    check(homeScreenFromStored(7, HomeScreen::Classic) == HomeScreen::Classic, "home: garbage = fallback");
    check(!std::strcmp(homeScreenLabel(HomeScreen::Classic), "Classic tiles"), "home label Classic");
    check(!std::strcmp(homeScreenLabel(HomeScreen::TvRoom), "TV Room remote"), "home label TV Room");

    if (failures) { std::fprintf(stderr, "%d FAILED\n", failures); return 1; }
    std::printf("all passed\n");
    return 0;
}
