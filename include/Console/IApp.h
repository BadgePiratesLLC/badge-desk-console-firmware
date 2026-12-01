#pragma once
#include <lvgl.h>

// Desk-console app interface (Nexus 7ea89cbf, Badge desk console P1).
//
// One file per app, always. Adding app #4 means: write NewApp.h/.cpp
// implementing this interface, add one line to APP_LIST in AppManager.cpp.
// Nothing else in the framework changes for a new app — if it does, the
// framework leaked an assumption and needs fixing, not the new app bent to
// fit it.
//
// Lifecycle: the AppManager owns exactly one app's screen at a time.
//   onEnter()  — build your lv_obj_t tree under the parent given to you.
//                Called once, when the app becomes active (rotary encoder
//                app-switch, or touch navigation — see onEncoderTurn()).
//   onExit()   — tear down anything you created. The AppManager deletes the
//                parent container after this returns, so lv_obj_del on your
//                own children is optional but destroying non-LVGL resources
//                (timers, allocations) here is not.
//   onTick()   — called every main-loop iteration while this app is active.
//                Keep it cheap; this runs alongside lv_timer_handler().
//   onTouch()  — a tap landed inside this app's screen, given as a raw
//                screen point. Most apps don't need this: LVGL's own
//                indev already delivers LV_EVENT_CLICKED to any clickable
//                lv_obj you create (see CardApp for tap-to-drill-into-a-
//                card navigation built that way, same pattern QA/Menu.cpp's
//                create_back_button already uses). This raw hook exists
//                for apps that want touch without building clickable
//                widgets. NOTE (Nexus 7c9c1a15): touch-for-navigation is
//                now a real thing — CardApp's list screen is tap-driven —
//                this no longer applies only to in-app actions.
//   onEncoderTurn() — the rotary encoder turned while this app is active,
//                reported as +1 (right) or -1 (left). Return true if the
//                app consumed it as an in-app action (e.g. CardApp moving
//                its list selection); AppManager then does NOT treat the
//                turn as an app-switch. Return false (the default) to keep
//                the old behavior — encoder always switches apps. This is
//                what makes the encoder a secondary input for card
//                selection without losing its primary job of cycling apps.
//   name()     — short label shown in the app-switcher header.
//   fullScreen() — Nexus 4ea60fad. Return true to have AppManager collapse
//                the app-switcher header to zero height and give this app
//                the whole root instead of just `content`. Default false
//                keeps today's always-a-header behavior for every existing
//                app. The desk console's tile grid needs the full 320x240
//                panel (Kevin's approved mockups assume it, no reserved
//                top bar) — and on this hardware (HAS_ROTARY_ENCODER=0)
//                the header's only job, showing/switching the app name,
//                was already dead weight, since there's no input that
//                reaches a second app.
class IApp {
public:
    virtual ~IApp() = default;
    virtual void onEnter(lv_obj_t* parent) = 0;
    virtual void onExit() = 0;
    virtual void onTick() {}
    virtual void onTouch(lv_point_t point) {}
    virtual bool onEncoderTurn(int direction) { return false; }
    virtual bool fullScreen() const { return false; }
    virtual const char* name() const = 0;
};
