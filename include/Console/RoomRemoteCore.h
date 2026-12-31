#pragma once
#include <stdint.h>
#include <stddef.h>

// TV Room remote: pure logic, no LVGL and no Arduino (Nexus 3844dcbc).
//
// Everything the screen decides about WHAT to show lives here so it can be
// unit-tested on the host and so the headless simulator (sim/) and the real
// firmware render the same decision. RoomRemoteView turns a RemoteModel into
// LVGL widgets; RoomRemoteLink fills a RemoteModel from Home Assistant.
//
// Kare's round 2 picture is the spec (agent-repo design/kare/50a5cf96).
// Kevin's two changes of 2026-12-30: no TV power tile, and a Back 10 sec
// button next to Play/Pause.
namespace RoomRemoteCore {

// ---- Status word (Jared 2026-12-30 17:32) -------------------------------
// A TV room console never has a computer, so the status follows Wi-Fi and
// Home Assistant only. "Waiting" (no PC has pushed data) must never appear.
enum class Link : uint8_t {
    Ok,        // Wi-Fi up and the Home Assistant link is live
    NoWifi,    // no Wi-Fi
    NoHa,      // Wi-Fi up, Home Assistant not answering (or not set up)
};

// "Connected" when everything works, "No connection" otherwise.
const char* statusWord(Link link);

// First line / second line of the now-playing strip when HA is not answering.
const char* offlineHeadline(Link link); // "Can't reach Home Assistant" / "No Wi-Fi"
const char* offlineSubline(Link link);  // "Trying again"

// ---- Now playing --------------------------------------------------------
enum class Play : uint8_t { Playing, Paused, Idle /* nothing playing */ };

// ---- Per-tile state -----------------------------------------------------
// Light/volume/transport tiles share one tri-state plus the two transient
// ones Kare drew ("Waiting..." after a send, "?" for unknown).
enum class Light : uint8_t { Off, On, Unknown };

// What the Back 10 tile shows. It only ever claims what the TV did, and it
// never shows a success tick (Kare, notes.md).
enum class Back10Look : uint8_t {
    Ready,       // normal tile
    Waiting,     // sent, amber frame "Waiting..." (max 5 s)
    DidntWork,   // amber frame "Didn't work" for 2 s
    NotInApp,    // app known not to allow it: dashed, dimmed, does nothing
    NotTested,   // app not in Gilfoyle's proven list yet: same look, own word
};

// ---- Back 10 method table (Gilfoyle's test 616e65e8) --------------------
// Jared: "Back 10 uses the method he proved for each app." The proven
// methods are DATA, kept in one table (back10MethodForApp) so filling it in
// after the test is a one-line change per app and nothing else moves.
// Until an app has a row, it is NotTested: the tile says so and sends
// nothing. We never guess a key press at a real TV.
enum class Back10Method : uint8_t {
    NotTested,   // no proof yet: tile is dimmed, sends nothing
    Unsupported, // proven that this app ignores it: dimmed, sends nothing
    Seek,        // HA media_seek to (position - 10 s); verifiable by position
    Key,         // HA remote key press named in Back10Entry::key
};

struct Back10Entry {
    const char* app;      // app name as the TV entity reports it, case-insensitive
    Back10Method method;
    const char* key;      // for Key: the remote command name, else nullptr
};

// Looks the app name up in the table. Unknown / empty name = NotTested.
Back10Entry back10EntryForApp(const char* appName);

// Tile look to show BEFORE any tap, given the app on screen.
Back10Look back10IdleLook(const char* appName);

// After a Seek, did the position really move back? posBeforeS is what the TV
// reported at the tap, posAfterS what it reports now, elapsedS the seconds
// since the tap. A playing TV advances by elapsedS on its own, so success is
// "moved back by at least ~5 s relative to where it would have been".
// Returns -1 when position is not available (cannot tell), 1 = worked, 0 = no.
int back10SeekWorked(int posBeforeS, int posAfterS, int elapsedS, bool playing);

// ---- The whole screen ---------------------------------------------------
constexpr int LIGHT_COUNT = 3;

// Which control is currently held down (touch-down feedback), -1 = none.
enum class Ctl : int8_t {
    None = -1,
    Back10 = 0, PlayPause, Skip,
    Light0, Light1, Light2,
    VolDown, VolUp,
    Gear, Arrow,
    COUNT
};

struct RemoteModel {
    Link link = Link::Ok;
    bool night = false;            // night look (warm, no bright blue/white)
    uint8_t page = 0;              // 0 = TV room (this ticket), 1 = Shop (sketch only)

    // Now playing
    Play play = Play::Idle;
    char app[24] = "";             // "Netflix", "YouTube"
    char title[64] = "";           // empty = no title line
    bool tvStateKnown = true;      // false: entity says unavailable/unknown

    // Big clock for the "nothing playing" view and the status-bar clock
    char clock[12] = "9:40 PM";
    char date[24] = "Tuesday, Dec 30";
    int tempF = 37;
    bool haveWeather = true;

    Back10Look back10 = Back10Look::Ready;

    Light lights[LIGHT_COUNT] = { Light::Off, Light::Off, Light::Off };
    bool lightWaiting[LIGHT_COUNT] = { false, false, false };

    Ctl pressed = Ctl::None;
    bool playWaiting = false;      // Play/Pause sent, no answer yet
};

// Display names of the three light tiles (fixed in Kare's picture).
const char* lightName(int index);

// What the now-playing strip shows as the app line / title line, after the
// rules in Kare's notes: empty title = bigger app name, no word "unknown".
struct NowPlayingText {
    bool showClockView;     // nothing playing / no app: big clock + weather
    bool offline;           // HA not answering: headline + subline
    char appLine[28];       // upper-cased app name, "" when only a title line
    char titleLine[64];     // "" when empty title
    bool bigAppOnly;        // no title: app name at 22 bold white, no title line
};
NowPlayingText nowPlaying(const RemoteModel& m);

// True when buttons must be dimmed and do nothing (no connection).
bool controlsDisabled(const RemoteModel& m);

// Play/Pause shows what tapping it will do.
bool playTileShowsPause(const RemoteModel& m); // playing -> pause bars

// Back 10, Play/Pause, Skip are hidden while nothing plays.
bool transportVisible(const RemoteModel& m);

// Does a tap on this control do anything right now?
bool tapAllowed(const RemoteModel& m, Ctl c);

// ---- Night schedule ----------------------------------------------------
// Default 10 PM to 6 AM. The console's existing SleepSchedule owns the real
// schedule and the backlight; this only answers "show the night look?".
bool isNightHour(int hour24, int startHour = 22, int endHour = 6);

// Backlight percent used for the night look (about 15 % in Kare's notes).
constexpr int NIGHT_BACKLIGHT_PCT = 15;

// ---- Which home screen (Settings > Display) ----------------------------
enum class HomeScreen : uint8_t { Classic = 0, TvRoom = 1 };
const char* homeScreenLabel(HomeScreen h); // "TV Room remote" / "Classic tiles"
HomeScreen homeScreenFromStored(uint8_t stored, HomeScreen fallback);

} // namespace RoomRemoteCore
