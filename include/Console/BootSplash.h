#pragma once

// Boot splash v2 — Nexus b6278d97, follows f43f153a's first splash and this
// file's own round-1 (3-variant) draft. Kevin on round 1's three options
// (12-01 20:5x CT, via Jared): "2!! .. that is it.. perfect.. lets go with
// 2" — Option 2, "DOS": pure ASCII figlet-font "BP LABS" wordmark on a
// literal 53x30 character grid, steel-blue frame, vertical-fade logo,
// ANSI-palette chrome. Round 1's Boxed/Banner/Terminal variants are
// superseded (see git history before this commit) — this file now draws
// only the picked design.
//
// Every row below is the EXACT text Jared relayed from Kevin's pick,
// reproduced character-for-character (see the ticket comment, 2026-12-02,
// for the full grid) and printed one 6x8 cell at a time through
// Canvas::drawChar() — plain ASCII characters (`_ | \ / - \``), not CP437
// block/shade glyphs, because that literal figlet art IS what Kevin
// approved; this is the "or plain ASCII chars in a pixel/terminal font"
// half of the ticket's AC1, not a smooth bitmap.
//
// Kevin's same-day add-on (~21:00 CT, via Jared): "ready will change with
// the checking right.. so as it goes through.. have it type out what is
// happening.. like it is a console being worked." The bottom-left status
// line is now a live, scrolling, typed boot log (Log namespace below) —
// rows 24-27 of the grid — instead of v1's single static "> ready" line.
// Log::start()/appendResult() take the REAL text of each real boot step as
// console_main.cpp's setup() reaches it; nothing here is canned. The
// typewriter reveal is driven by wall-clock time (nowMs, passed in by the
// caller — this header stays Arduino-free so sim/boot/boot_sim_main.cpp
// can link it unmodified), so calling Log::render() again from inside an
// already-blocking wait (WiFiProvisioning's connect-retry loop, OTA's
// download-progress callback) animates the active line WHILE that work
// happens, at zero added boot cost: if the real step finishes before its
// line finishes typing, the very next render() call just jumps the reveal
// forward to catch up (see revealCountFor()'s comment).
//
// Templated on Canvas exactly like round 1: runs against the real `tft`
// (TFT_eSPI, Hardware/Screen_Module.h) in firmware AND against
// sim/boot/FakeTFT.h's headless stand-in for sim/boot/boot_sim_main.cpp's
// sim/out/boot_*.png. Canvas needs exactly: fillScreen(color),
// drawChar(x,y,code,fg,bg,size), color565(r,g,b) — the grid is a fixed
// 53x30 regardless of what the real panel reports, so unlike round 1,
// nothing here calls width()/height().
//
// No offscreen framebuffer anywhere in here (mind the heap — Nexus
// b6e31c9b): every draw()/Log::render() call writes straight through
// Canvas to whatever it already owns, and Log's state is one small fixed
// array (kMaxEntries * (kMaxLen+1) bytes, ~400B), never heap-allocated.
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace BootSplash {

constexpr int kCols = 53;
constexpr int kRows = 30;
constexpr int kCellW = 6;
constexpr int kCellH = 8;

// ---- ANSI-palette colors, exactly as relayed from Kevin's pick ----
constexpr uint32_t kGround = 0x000000;
constexpr uint32_t kFrameHex = 0x286EFF;    // steel blue (40,110,255)
constexpr uint32_t kTitleHex = 0x00DCFF;    // cyan (0,220,255)
constexpr uint32_t kVersionHex = 0xFFDC00;  // yellow (255,220,0)
constexpr uint32_t kUrlHex = 0x788296;      // grey (120,130,150)
// Logo rows 3-8 vertical fade stops: white -> light blue -> blue -> deep blue
constexpr uint32_t kLogoStop0 = 0xEBF0FF; // (235,240,255)
constexpr uint32_t kLogoStop1 = 0x96C8FF; // (150,200,255)
constexpr uint32_t kLogoStop2 = 0x286EFF; // (40,110,255)
constexpr uint32_t kLogoStop3 = 0x1E3CC8; // (30,60,200)
// Boot log: green lines, red FAIL, yellow retry/warn — spec gave exact
// numbers for green only ("> ready_" green (60,230,90)); FAIL/retry reuse
// an ANSI-reasonable red and the version line's own yellow rather than
// inventing unreviewed numbers.
constexpr uint32_t kLogGreenHex = 0x3CE65A; // (60,230,90)
constexpr uint32_t kLogRedHex = 0xFF3C3C;
constexpr uint32_t kLogYellowHex = kVersionHex;

struct Rgb { uint8_t r, g, b; };

constexpr Rgb fromHex(uint32_t h) {
    return Rgb{static_cast<uint8_t>((h >> 16) & 0xFF), static_cast<uint8_t>((h >> 8) & 0xFF),
               static_cast<uint8_t>(h & 0xFF)};
}

inline Rgb lerpRgb(Rgb a, Rgb b, float t) {
    return Rgb{
        static_cast<uint8_t>(a.r + (b.r - a.r) * t),
        static_cast<uint8_t>(a.g + (b.g - a.g) * t),
        static_cast<uint8_t>(a.b + (b.b - a.b) * t),
    };
}

// rowIdx 0..5 across the 6 logo rows -> position along the 4-stop fade.
inline Rgb logoRowColor(int rowIdx) {
    const Rgb stops[4] = {fromHex(kLogoStop0), fromHex(kLogoStop1), fromHex(kLogoStop2), fromHex(kLogoStop3)};
    float t = rowIdx / 5.0f; // 0..1 across 6 rows (indices 0..5)
    float segT = t * 3.0f;   // 0..3 across 3 segments between 4 stops
    int seg = static_cast<int>(segT);
    if (seg > 2) seg = 2;
    float localT = segT - seg;
    return lerpRgb(stops[seg], stops[seg + 1], localT);
}

template <typename Canvas>
uint16_t rgb(Canvas& tft, uint32_t hex) {
    return tft.color565((hex >> 16) & 0xFF, (hex >> 8) & 0xFF, hex & 0xFF);
}

template <typename Canvas>
uint16_t rgb(Canvas& tft, Rgb c) {
    return tft.color565(c.r, c.g, c.b);
}

template <typename Canvas>
void putChar(Canvas& tft, int x, int y, uint8_t code, uint16_t fg, uint16_t bg, uint8_t size) {
    tft.drawChar(x, y, code, fg, bg, size);
}

template <typename Canvas>
void putStr(Canvas& tft, int x, int y, const char* s, uint16_t fg, uint16_t bg, uint8_t size) {
    int cw = kCellW * size;
    for (const unsigned char* p = reinterpret_cast<const unsigned char*>(s); *p; ++p) {
        putChar(tft, x, y, *p, fg, bg, size);
        x += cw;
    }
}

template <typename Canvas>
void putStrCentered(Canvas& tft, int cx, int y, const char* s, uint16_t fg, uint16_t bg, uint8_t size) {
    int w = static_cast<int>(strlen(s)) * kCellW * size;
    putStr(tft, cx - w / 2, y, s, fg, bg, size);
}

template <typename Canvas>
void putRun(Canvas& tft, int x, int y, uint8_t code, int count, uint16_t fg, uint16_t bg, uint8_t size) {
    int cw = kCellW * size;
    for (int i = 0; i < count; i++) {
        putChar(tft, x, y, code, fg, bg, size);
        x += cw;
    }
}

template <typename Canvas>
void putRunCentered(Canvas& tft, int cx, int y, uint8_t code, int count, uint16_t fg, uint16_t bg, uint8_t size) {
    int w = count * kCellW * size;
    putRun(tft, cx - w / 2, y, code, count, fg, bg, size);
}

// Single-cell-thick box frame out of plain ASCII '+'/'-'/'|' — the exact
// characters in Kevin's picked grid, not CP437 box-drawing glyphs.
template <typename Canvas>
void putBoxFrame(Canvas& tft, int cols, int rows, uint16_t fg, uint16_t bg) {
    int cw = kCellW, ch = kCellH;
    putChar(tft, 0, 0, '+', fg, bg, 1);
    putRun(tft, cw, 0, '-', cols - 2, fg, bg, 1);
    putChar(tft, cw * (cols - 1), 0, '+', fg, bg, 1);
    for (int r = 1; r < rows - 1; r++) {
        int y = r * ch;
        putChar(tft, 0, y, '|', fg, bg, 1);
        putChar(tft, cw * (cols - 1), y, '|', fg, bg, 1);
    }
    int yBottom = (rows - 1) * ch;
    putChar(tft, 0, yBottom, '+', fg, bg, 1);
    putRun(tft, cw, yBottom, '-', cols - 2, fg, bg, 1);
    putChar(tft, cw * (cols - 1), yBottom, '+', fg, bg, 1);
}

// The figlet "doom"-font "BP LABS" wordmark, reproduced verbatim from
// Kevin's picked mockup (ticket comment, 2026-12-02) — 6 rows, 51 columns
// each (the grid's inner width, cols 1-51 between the left/right '|').
constexpr const char* kLogoRows[6] = {
    "    ____________   _       ___  ______  _____      ",
    "    | ___ \\ ___ \\ | |     / _ \\ | ___ \\/  ___|     ",
    "    | |_/ / |_/ / | |    / /_\\ \\| |_/ /\\ `--.      ",
    "    | ___ \\  __/  | |    |  _  || ___ \\ `--. \\     ",
    "    | |_/ / |     | |____| | | || |_/ //\\__/ /     ",
    "    \\____/\\_|     \\_____/\\_| |_/\\____/ \\____/      ",
};
constexpr int kLogoFirstRow = 3; // grid row the first logo line sits on

constexpr int kTitleRow = 11;
constexpr int kDividerRow = 13;
constexpr int kDividerLen = 41; // '=' count, centered (matches the picked grid exactly)
constexpr int kVersionRow = 16;
constexpr int kUrlRow = 22;

// Live scrolling boot log — Kevin's "type out what is happening" add-on.
// Owns grid rows 24-27 (between the badgepirates.com line at row 22 and
// the bottom frame), one column in from the left border (matches the
// picked grid's "| > ready_" indent exactly).
namespace Log {

constexpr uint32_t kCharIntervalMs = 20; // 15-25ms/char per spec, midpoint
constexpr uint32_t kCursorBlinkMs = 500;
constexpr int kVisibleRows = 4; // grid rows 24-27
constexpr int kFirstRow = 24;
constexpr int kX = 2 * kCellW; // one column in from the left border
constexpr int kMaxLen = 50;    // grid's inner width (51) minus that 1-col indent
constexpr int kMaxEntries = 8; // generous for a ~5-6 step boot; fixed array, never grows

enum class Level : uint8_t { Info, Fail, Warn };

struct Entry {
    char text[kMaxLen + 1] = {0};
    Level level = Level::Info;
    uint32_t startMs = 0;
};

// Function-local statics, not plain inline variables: this header's
// target toolchain (arduino-esp32 2.0.11 / esp-idf ~4.4) builds as
// gnu++11, which only warns (doesn't error) on an `inline` namespace-scope
// variable — relying on that would be one accidental second #include of
// this header away from silently duplicating boot-log state. A
// function-local static is well-defined in every C++ standard this code
// might ever build under.
struct State {
    Entry entries[kMaxEntries];
    int count = 0;
};

inline State& state() {
    static State s;
    return s;
}

// Begins a new log line with a real boot step's real label as it actually
// starts (e.g. "> wifi BenNet ..."). No "finalize the old line" call is
// needed: render() below always fully reveals every line except the most
// recent one, so the previous active line is implicitly done the instant
// a new one starts — which is also always true, since boot steps run one
// at a time.
inline void start(uint32_t nowMs, const char* text, Level level = Level::Info) {
    State& s = state();
    if (s.count >= kMaxEntries) {
        // Scroll the fixed buffer: drop the oldest entry. In practice a
        // boot sequence is ~5-6 steps, well under kMaxEntries, so this
        // path is just a safety net, not the normal case.
        for (int i = 1; i < kMaxEntries; i++) s.entries[i - 1] = s.entries[i];
        s.count = kMaxEntries - 1;
    }
    Entry& e = s.entries[s.count++];
    strncpy(e.text, text, kMaxLen);
    e.text[kMaxLen] = 0;
    e.level = level;
    e.startMs = nowMs;
}

// Appends a real step's real result to the line start() began (e.g. turns
// "> wifi BenNet ..." into "> wifi BenNet ... 192.168.4.42"). startMs is
// left untouched on purpose: by the time a real step's result is known,
// wall-clock time has usually already typed most or all of the prefix, so
// the next render() just reveals the appended text at the same pace — or,
// if the step ran long enough that elapsed time already exceeds the new
// (longer) length, reveals it all at once. Either way this is what "don't
// slow boot down" / "if a step finishes before its line is typed, the
// line finishes typing quickly" asks for: never adds a delay here.
inline void appendResult(const char* suffix, Level level = Level::Info) {
    State& s = state();
    if (s.count == 0) return;
    Entry& e = s.entries[s.count - 1];
    size_t len = strlen(e.text);
    if (len < kMaxLen) {
        strncat(e.text, suffix, kMaxLen - len);
    }
    e.level = level;
}

inline int revealCountFor(const Entry& e, uint32_t nowMs) {
    int len = static_cast<int>(strlen(e.text));
    uint32_t elapsed = nowMs - e.startMs; // wraps safely (unsigned) across millis() rollover
    int n = static_cast<int>(elapsed / kCharIntervalMs);
    if (n > len) n = len;
    if (n < 0) n = 0;
    return n;
}

inline uint32_t colorHexFor(Level level) {
    switch (level) {
        case Level::Fail: return kLogRedHex;
        case Level::Warn: return kLogYellowHex;
        default: return kLogGreenHex;
    }
}

template <typename Canvas>
void renderRow(Canvas& tft, int y, const char* text, int revealLen, uint16_t fg, uint16_t bg, bool showCursor) {
    char buf[kMaxLen + 1];
    memset(buf, ' ', kMaxLen);
    int n = revealLen < kMaxLen ? revealLen : kMaxLen;
    if (n > 0) memcpy(buf, text, n);
    if (showCursor && n < kMaxLen) buf[n] = '_';
    buf[kMaxLen] = 0;
    putStr(tft, kX, y, buf, fg, bg, 1);
}

// Redraws the 4-row log window. Safe and cheap to call often (e.g. from
// inside an already-blocking wait) — only the active (most recent) line's
// reveal count can change between calls; everything else redraws
// identically.
template <typename Canvas>
void render(Canvas& tft, uint32_t nowMs) {
    State& s = state();
    const uint16_t ground = rgb(tft, kGround);
    bool cursorOn = ((nowMs / kCursorBlinkMs) % 2) == 0;
    int firstIdx = s.count > kVisibleRows ? s.count - kVisibleRows : 0;
    int rowsShown = s.count - firstIdx;
    for (int r = 0; r < kVisibleRows; r++) {
        int y = (kFirstRow + r) * kCellH;
        if (r < rowsShown) {
            int idx = firstIdx + r;
            Entry& e = s.entries[idx];
            bool isLast = (idx == s.count - 1);
            int revealLen = isLast ? revealCountFor(e, nowMs) : static_cast<int>(strlen(e.text));
            uint16_t fg = rgb(tft, colorHexFor(e.level));
            renderRow(tft, y, e.text, revealLen, fg, ground, isLast && cursorOn);
        } else {
            renderRow(tft, y, "", 0, ground, ground, false);
        }
    }
}

} // namespace Log

// Draws the frame/logo/title/divider/version/url chrome ONCE. The caller
// drives Log::start()/appendResult()/render() separately (see Log's
// comment above) — there's nothing for this function to hand back; the
// log area's position is Log::kFirstRow, a fixed grid row, not something
// that depends on this call.
template <typename Canvas>
void draw(Canvas& tft, const char* productName, const char* versionStr) {
    const uint16_t ground = rgb(tft, kGround);
    const uint16_t frameColor = rgb(tft, kFrameHex);
    const uint16_t titleColor = rgb(tft, kTitleHex);
    const uint16_t versionColor = rgb(tft, kVersionHex);
    const uint16_t urlColor = rgb(tft, kUrlHex);

    tft.fillScreen(ground);
    putBoxFrame(tft, kCols, kRows, frameColor, ground);

    for (int i = 0; i < 6; i++) {
        uint16_t rowColor = rgb(tft, logoRowColor(i));
        putStr(tft, kCellW, (kLogoFirstRow + i) * kCellH, kLogoRows[i], rowColor, ground, 1);
    }

    char titleBuf[40];
    snprintf(titleBuf, sizeof(titleBuf), "[ %s ]", productName);
    putStrCentered(tft, (kCols * kCellW) / 2, kTitleRow * kCellH, titleBuf, titleColor, ground, 1);

    putRunCentered(tft, (kCols * kCellW) / 2, kDividerRow * kCellH, '=', kDividerLen, frameColor, ground, 1);

    char verBuf[24];
    snprintf(verBuf, sizeof(verBuf), ">>  v%s  <<", versionStr);
    putStrCentered(tft, (kCols * kCellW) / 2, kVersionRow * kCellH, verBuf, versionColor, ground, 1);

    putStrCentered(tft, (kCols * kCellW) / 2, kUrlRow * kCellH, "//  badgepirates.com  //", urlColor, ground, 1);
}

} // namespace BootSplash
