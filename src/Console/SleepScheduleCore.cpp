#include "Console/SleepScheduleCore.h"

namespace SleepScheduleCore {

bool inNightWindow(const Settings& cfg, int hour, bool clockSynced) {
    if (cfg.nightStartH == cfg.nightEndH) return false; // degenerate = no schedule configured
    if (!clockSynced) return false;
    if (cfg.nightStartH < cfg.nightEndH) {
        return hour >= cfg.nightStartH && hour < cfg.nightEndH;
    }
    return hour >= cfg.nightStartH || hour < cfg.nightEndH; // wraps midnight, e.g. 22 -> 7
}

Action tick(const Settings& cfg, RuntimeState& rt, uint32_t now, int hour,
            bool clockSynced, uint32_t dimDurationMs) {
    bool night = inNightWindow(cfg, hour, clockSynced);

    if (rt.state == BacklightState::Off || rt.state == BacklightState::Dimmed) {
        // A night-induced sleep clears itself the moment the window ends —
        // the schedule means "dark during these hours," not "dark until
        // someone taps it." An idle-timeout sleep (offDueToNight == false)
        // is unaffected and still waits for a tap.
        if (rt.offDueToNight && !night) {
            rt.offDueToNight = false;
            rt.state = BacklightState::Awake;
            rt.lastActivityMs = now;
            rt.nightOverrideUntilMs = 0;
            return Action::WakeToAwake;
        }
    }

    if (rt.state == BacklightState::Off) return Action::None; // waiting for a touch; nothing to drive

    if (rt.state == BacklightState::Dimmed) {
        if (now - rt.dimStartedMs >= dimDurationMs) {
            rt.state = BacklightState::Off;
            return Action::EnterOff;
        }
        return Action::None;
    }

    // rt.state == Awake. The night schedule wins over every mode's own
    // daytime behavior — Nexus 5dfe58df follow-up: AlwaysOn and Timeout no
    // longer bypass the night window the way AlwaysOn used to.
    if (night) {
        bool nightOverrideActive = rt.nightOverrideUntilMs != 0;
        if (nightOverrideActive) {
            if ((int32_t)(now - rt.nightOverrideUntilMs) >= 0) {
                rt.offDueToNight = true;
                rt.state = BacklightState::Dimmed;
                rt.dimStartedMs = now;
                return Action::EnterDim;
            }
            return Action::None;
        }
        // Night window just started (or the prior wake override already
        // elapsed above) with no fresh tap to extend it — screen goes dark
        // for the night "regardless of activity", no idle grace, and
        // regardless of mode.
        rt.offDueToNight = true;
        rt.state = BacklightState::Dimmed;
        rt.dimStartedMs = now;
        return Action::EnterDim;
    }

    // Daytime: apply the selected mode's own behavior. Mode::Schedule's day
    // behavior is identical to Mode::AlwaysOn's (no idle timeout) — the
    // only thing Mode::Schedule still has that AlwaysOn doesn't is the UI's
    // on-badge entry point for editing the night hours.
    if (cfg.mode == Mode::AlwaysOn || cfg.mode == Mode::Schedule) return Action::None;

    // Mode::Timeout
    if (cfg.idleTimeoutMin == 0) return Action::None; // "Never" (UI maps this to AlwaysOn, but stay safe)
    uint32_t timeoutMs = (uint32_t)cfg.idleTimeoutMin * 60000UL;
    if (now - rt.lastActivityMs >= timeoutMs) {
        rt.offDueToNight = false;
        rt.state = BacklightState::Dimmed;
        rt.dimStartedMs = now;
        return Action::EnterDim;
    }
    return Action::None;
}

bool noteActivity(const Settings& cfg, RuntimeState& rt, uint32_t now, int hour,
                   bool clockSynced, uint32_t nightWakeMs) {
    rt.lastActivityMs = now;
    bool wasAsleep = rt.state != BacklightState::Awake;
    rt.state = BacklightState::Awake;
    if (wasAsleep) {
        // Only the tap that actually wakes the badge grants the
        // night-window override deadline. Further activity while already
        // awake during that window must NOT push the deadline out again —
        // "regardless of activity" is the whole point of the schedule.
        rt.offDueToNight = false;
        uint32_t wakeMs = cfg.idleTimeoutMin > 0 ? (uint32_t)cfg.idleTimeoutMin * 60000UL : nightWakeMs;
        rt.nightOverrideUntilMs = inNightWindow(cfg, hour, clockSynced) ? now + wakeMs : 0;
    }
    return wasAsleep;
}

} // namespace SleepScheduleCore
