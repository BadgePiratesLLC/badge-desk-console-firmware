// Host-side unit tests for Console/SleepScheduleCore — Nexus 5dfe58df
// follow-up (Kevin 12-10: night schedule must always win, regardless of
// mode). Deliberately plain C++17, zero Arduino/ESP32 dependencies, so it
// builds with a stock g++/clang++ and runs in CI without the PlatformIO
// toolchain:
//
//   g++ -std=c++17 -I include -o /tmp/sleep_schedule_core_test \
//       test/sleep_schedule_core_test.cpp src/Console/SleepScheduleCore.cpp
//   /tmp/sleep_schedule_core_test
//
// Covers: midnight-crossing window membership (including both boundaries),
// mode-independence of the night override (the actual bug), reboot during
// the night window (first tick after a cold RuntimeState must go dark
// immediately, not wait for an idle timer), night-end auto-wake with no
// tap, and that the window math only ever looks at the `hour` it's handed
// — never assumes it advances monotonically with `now`, which is what
// makes it correct across a DST spring-forward/fall-back jump without this
// file needing to know anything about time zones (that's ConsoleClock's
// job).
#include "Console/SleepScheduleCore.h"

#include <cstdio>
#include <cstdlib>
#include <initializer_list>

using namespace SleepScheduleCore;

namespace {

int failures = 0;

void check(bool cond, const char* label) {
    if (!cond) {
        std::fprintf(stderr, "FAIL: %s\n", label);
        failures++;
    } else {
        std::printf("ok: %s\n", label);
    }
}

constexpr uint32_t kDimMs = 30000;
constexpr uint32_t kNightWakeMs = 60000;

Settings nightSchedule(Mode mode, uint8_t idleMin = 15) {
    Settings cfg;
    cfg.mode = mode;
    cfg.idleTimeoutMin = idleMin;
    cfg.nightStartH = 22;
    cfg.nightEndH = 7;
    return cfg;
}

} // namespace

static void test_window_membership_midnight_crossing() {
    Settings cfg = nightSchedule(Mode::Schedule);
    // Deep night, both sides of midnight.
    check(inNightWindow(cfg, 23, true), "hour 23 is in the 22-7 night window");
    check(inNightWindow(cfg, 0, true), "hour 0 is in the 22-7 night window");
    check(inNightWindow(cfg, 3, true), "hour 3 is in the 22-7 night window");
    // Boundaries: [start, end) on each side of the wrap.
    check(inNightWindow(cfg, 22, true), "hour 22 (start) is in the night window");
    check(!inNightWindow(cfg, 7, true), "hour 7 (end) is NOT in the night window");
    // Clearly daytime.
    check(!inNightWindow(cfg, 12, true), "hour 12 is daytime");
    check(!inNightWindow(cfg, 21, true), "hour 21 is daytime");
    check(!inNightWindow(cfg, 8, true), "hour 8 is daytime");
}

static void test_window_membership_non_wrapping() {
    // Not how the UI ships it today, but the math must hold for a
    // same-day window too (start < end).
    Settings cfg = nightSchedule(Mode::Schedule);
    cfg.nightStartH = 1;
    cfg.nightEndH = 5;
    check(inNightWindow(cfg, 2, true), "hour 2 is inside a same-day 1-5 window");
    check(!inNightWindow(cfg, 6, true), "hour 6 is outside a same-day 1-5 window");
    check(!inNightWindow(cfg, 0, true), "hour 0 is outside a same-day 1-5 window");
}

static void test_degenerate_window_and_unsynced_clock() {
    Settings cfg = nightSchedule(Mode::Schedule);
    cfg.nightStartH = cfg.nightEndH = 22;
    check(!inNightWindow(cfg, 23, true), "degenerate start==end window is never active");

    Settings cfg2 = nightSchedule(Mode::Schedule);
    check(!inNightWindow(cfg2, 23, false), "unsynced clock never forces the screen off");
}

static void test_night_wins_regardless_of_mode() {
    // This is the actual bug: previously AlwaysOn (and Timeout) bypassed
    // the night window entirely. tick() must now force Dimmed->Off during
    // the night for all three modes.
    for (Mode m : {Mode::AlwaysOn, Mode::Timeout, Mode::Schedule}) {
        Settings cfg = nightSchedule(m);
        RuntimeState rt;
        rt.state = BacklightState::Awake;
        rt.lastActivityMs = 0;

        Action a = tick(cfg, rt, /*now=*/1000, /*hour=*/23, /*synced=*/true, kDimMs);
        check(a == Action::EnterDim && rt.state == BacklightState::Dimmed,
              m == Mode::AlwaysOn ? "AlwaysOn: night forces Dimmed on first tick"
              : m == Mode::Timeout ? "Timeout: night forces Dimmed on first tick"
                                    : "Schedule: night forces Dimmed on first tick");
        check(rt.offDueToNight, "offDueToNight set after a night-induced dim");

        Action b = tick(cfg, rt, /*now=*/1000 + kDimMs, /*hour=*/23, /*synced=*/true, kDimMs);
        check(b == Action::EnterOff && rt.state == BacklightState::Off,
              "night-induced Dimmed transitions to Off after the dim duration");
    }
}

static void test_reboot_during_night_window_goes_dark_immediately() {
    // A cold boot (fresh RuntimeState, state defaults to Awake) that lands
    // its first tick() inside the night window must go dark right away —
    // not wait for an idle timer, and not require Mode::Schedule.
    Settings cfg = nightSchedule(Mode::AlwaysOn);
    RuntimeState rt; // default-constructed: Awake, everything zeroed
    Action a = tick(cfg, rt, /*now=*/5000, /*hour=*/2, /*synced=*/true, kDimMs);
    check(a == Action::EnterDim, "reboot landing inside the night window dims on the very first tick");
}

static void test_night_end_auto_wakes_without_a_tap() {
    Settings cfg = nightSchedule(Mode::Timeout);
    RuntimeState rt;
    rt.state = BacklightState::Off;
    rt.offDueToNight = true;

    // Still night at hour 6 — stays off, no tap.
    Action stillNight = tick(cfg, rt, /*now=*/100000, /*hour=*/6, /*synced=*/true, kDimMs);
    check(stillNight == Action::None && rt.state == BacklightState::Off,
          "stays off while still inside the night window");

    // Hour crosses into day (7) — must wake on its own, no noteActivity() call.
    Action wake = tick(cfg, rt, /*now=*/100001, /*hour=*/7, /*synced=*/true, kDimMs);
    check(wake == Action::WakeToAwake && rt.state == BacklightState::Awake,
          "night end auto-wakes the backlight with no tap");
    check(!rt.offDueToNight, "offDueToNight clears once the night window ends");
}

static void test_idle_timeout_sleep_does_not_auto_wake_at_night_end() {
    // An idle-timeout sleep (offDueToNight == false) during the day must
    // NOT be treated as night-induced — it keeps waiting for a tap even if
    // the hour happens to tick past a night-window boundary.
    Settings cfg = nightSchedule(Mode::Timeout);
    RuntimeState rt;
    rt.state = BacklightState::Off;
    rt.offDueToNight = false;
    Action a = tick(cfg, rt, /*now=*/100000, /*hour=*/7, /*synced=*/true, kDimMs);
    check(a == Action::None && rt.state == BacklightState::Off,
          "an idle-timeout sleep (not night-induced) does not auto-wake at the night boundary");
}

static void test_tap_wakes_for_configured_timeout_then_sleeps_again() {
    Settings cfg = nightSchedule(Mode::AlwaysOn, /*idleMin=*/15);
    RuntimeState rt;
    rt.state = BacklightState::Off;
    rt.offDueToNight = true;

    bool wasAsleep = noteActivity(cfg, rt, /*now=*/200000, /*hour=*/23, /*synced=*/true, kNightWakeMs);
    check(wasAsleep, "a tap while off reports wasAsleep=true");
    check(rt.state == BacklightState::Awake, "a tap wakes to Awake");
    check(rt.nightOverrideUntilMs == 200000 + 15UL * 60000UL,
          "the wake window is the configured idle-timeout minutes, not a fixed 60s");

    // Before the override deadline: stays awake even though still night.
    Action still = tick(cfg, rt, /*now=*/200000 + 1000, /*hour=*/23, /*synced=*/true, kDimMs);
    check(still == Action::None && rt.state == BacklightState::Awake,
          "stays awake during the post-tap night override window");

    // At/after the deadline: goes dark again "regardless of activity".
    Action after = tick(cfg, rt, /*now=*/rt.nightOverrideUntilMs, /*hour=*/23, /*synced=*/true, kDimMs);
    check(after == Action::EnterDim && rt.state == BacklightState::Dimmed,
          "goes dark again once the post-tap night override window elapses");
}

static void test_further_activity_during_override_does_not_extend_it() {
    Settings cfg = nightSchedule(Mode::AlwaysOn, /*idleMin=*/15);
    RuntimeState rt;
    rt.state = BacklightState::Awake;
    rt.nightOverrideUntilMs = 300000;

    bool wasAsleep = noteActivity(cfg, rt, /*now=*/290000, /*hour=*/23, /*synced=*/true, kNightWakeMs);
    check(!wasAsleep, "noteActivity while already awake reports wasAsleep=false");
    check(rt.nightOverrideUntilMs == 300000,
          "further taps while already awake do not push the night override deadline out");
}

static void test_day_mode_behavior_unchanged_outside_night() {
    // AlwaysOn: never dims in the day, however long it's been idle.
    {
        Settings cfg = nightSchedule(Mode::AlwaysOn);
        RuntimeState rt;
        rt.state = BacklightState::Awake;
        rt.lastActivityMs = 0;
        Action a = tick(cfg, rt, /*now=*/999999999, /*hour=*/12, /*synced=*/true, kDimMs);
        check(a == Action::None, "AlwaysOn never dims in the day regardless of idle time");
    }
    // Timeout: dims after the configured idle minutes, during the day.
    {
        Settings cfg = nightSchedule(Mode::Timeout, /*idleMin=*/5);
        RuntimeState rt;
        rt.state = BacklightState::Awake;
        rt.lastActivityMs = 0;
        uint32_t justUnder = 5UL * 60000UL - 1;
        uint32_t atOrOver = 5UL * 60000UL;
        check(tick(cfg, rt, justUnder, /*hour=*/12, true, kDimMs) == Action::None,
              "Timeout: does not dim just under the idle minutes in the day");
        check(tick(cfg, rt, atOrOver, /*hour=*/12, true, kDimMs) == Action::EnterDim,
              "Timeout: dims at/after the idle minutes in the day");
    }
}

static void test_hour_need_not_advance_monotonically_with_now() {
    // Simulates a DST jump (or just NTP resync noise): `hour` can repeat or
    // jump non-monotonically relative to millis(). The decision must only
    // ever depend on the hour value handed to it for that call, not on any
    // assumption that hour advances in step with now.
    Settings cfg = nightSchedule(Mode::AlwaysOn);
    RuntimeState rt;
    rt.state = BacklightState::Awake;

    // Spring-forward-like jump: hour goes 1 -> 3 (skips 2) while now barely moves.
    check(tick(cfg, rt, 1000, /*hour=*/1, true, kDimMs) == Action::EnterDim,
          "hour 1 (still night) dims regardless of small now delta");
    rt.state = BacklightState::Awake; // reset for the next probe
    check(tick(cfg, rt, 1001, /*hour=*/3, true, kDimMs) == Action::EnterDim,
          "hour jumping straight to 3 (DST spring-forward) is still correctly night");

    // Fall-back-like repeat: hour goes back to 1 after having been 2.
    rt.state = BacklightState::Awake;
    check(tick(cfg, rt, 50000, /*hour=*/2, true, kDimMs) == Action::EnterDim,
          "hour 2 is night");
    rt.state = BacklightState::Awake;
    check(tick(cfg, rt, 50001, /*hour=*/1, true, kDimMs) == Action::EnterDim,
          "hour repeating back to 1 (DST fall-back) is still correctly night");
}

int main() {
    test_window_membership_midnight_crossing();
    test_window_membership_non_wrapping();
    test_degenerate_window_and_unsynced_clock();
    test_night_wins_regardless_of_mode();
    test_reboot_during_night_window_goes_dark_immediately();
    test_night_end_auto_wakes_without_a_tap();
    test_idle_timeout_sleep_does_not_auto_wake_at_night_end();
    test_tap_wakes_for_configured_timeout_then_sleeps_again();
    test_further_activity_during_override_does_not_extend_it();
    test_day_mode_behavior_unchanged_outside_night();
    test_hour_need_not_advance_monotonically_with_now();

    if (failures) {
        std::fprintf(stderr, "\n%d check(s) FAILED\n", failures);
        return 1;
    }
    std::printf("\nall checks passed\n");
    return 0;
}
