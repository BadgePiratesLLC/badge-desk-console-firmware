#pragma once
#include <lvgl.h>
#include "Console/RoomRemoteCore.h"

// TV Room remote screen (Nexus 3844dcbc): LVGL widgets for Kare's round 2
// picture (agent-repo design/kare/50a5cf96), 320x240. Pure view: it draws a
// RemoteModel and reports taps; it never talks to Home Assistant. The same
// class runs in the firmware (RoomRemoteApp) and in the headless simulator
// (sim/), so the pictures Jared reviews are drawn by the shipped code.
class RoomRemoteView {
public:
    // Called on touch-down (pressed=true) and on a completed tap (pressed=false).
    using TouchFn = void (*)(RoomRemoteCore::Ctl ctl, bool pressed, void* user);

    // Builds every widget once under `parent` (edge to edge, 320x240).
    void build(lv_obj_t* parent, TouchFn onTouch, void* user);

    // Restyles/shows/hides widgets to match the model. Cheap; call on change.
    void render(const RoomRemoteCore::RemoteModel& m);

    // Frees nothing LVGL-owned (the parent is deleted by the caller) but
    // forgets the pointers so a stale callback cannot touch dead objects.
    void destroy();

private:
    struct Dash {              // dashed frame drawn after the tile
        bool on = false;
        uint32_t color = 0;
    };
    struct Slot {
        lv_obj_t* tile = nullptr;
        lv_obj_t* icon = nullptr;
        lv_obj_t* icon2 = nullptr;   // overlay (the "10" on Back 10)
        lv_obj_t* icon3 = nullptr;   // Back 10 arrowhead
        lv_obj_t* label = nullptr;
        lv_obj_t* sub = nullptr;     // On/Off, Waiting... (light tiles)
        lv_obj_t* bulb = nullptr;    // twemoji bulb (replaced on state change)
        int8_t bulbState = -1;       // 0 off, 1 on, -1 none drawn
        Dash dash;
        RoomRemoteCore::Ctl ctl = RoomRemoteCore::Ctl::None;
        RoomRemoteView* owner = nullptr;
    };

    static void tileEvent(lv_event_t* e);
    static void dashDraw(lv_event_t* e);

    Slot& slot(RoomRemoteCore::Ctl c) { return slots_[(int)c]; }
    lv_obj_t* makeTile(RoomRemoteCore::Ctl c, int x, int y, int w, int h);
    void styleTile(Slot& s, uint32_t bg, uint32_t frame, int frameW, bool dashed, uint32_t dashColor);
    void renderLight(int i, const RoomRemoteCore::RemoteModel& m, bool night);

    lv_obj_t* root_ = nullptr;
    TouchFn onTouch_ = nullptr;
    void* user_ = nullptr;
    Slot slots_[(int)RoomRemoteCore::Ctl::COUNT];

    lv_obj_t* clock_ = nullptr;
    lv_obj_t* status_ = nullptr;
    lv_obj_t* statusDot_ = nullptr;
    lv_obj_t* nowTile_ = nullptr;
    lv_obj_t* nowApp_ = nullptr;
    lv_obj_t* nowTitle_ = nullptr;
    lv_obj_t* nowIcon_ = nullptr;
    lv_obj_t* nowState_ = nullptr;
    Dash nowDash_;
    lv_obj_t* bigClock_ = nullptr;
    lv_obj_t* bigDate_ = nullptr;
    lv_obj_t* bigNothing_ = nullptr;
    lv_obj_t* wxTile_ = nullptr;
    lv_obj_t* wxIcon_ = nullptr;
    lv_obj_t* wxTemp_ = nullptr;
    lv_obj_t* wxName_ = nullptr;
    lv_obj_t* dots_[2] = { nullptr, nullptr };
    lv_obj_t* offSub_ = nullptr;     // "Trying again"
    Dash offDash_;
};
