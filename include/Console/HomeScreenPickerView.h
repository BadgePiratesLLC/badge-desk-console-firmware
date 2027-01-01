#pragma once
#include <lvgl.h>
#include "Console/RoomRemoteCore.h"

// "Home screen" picker (Nexus 3844dcbc, Kare's "Switching back" picture):
// two cards, TV Room remote and Classic tiles. A tap on a card applies at
// once. This is the way back from the TV Room remote to today's tiles, so it
// must always work and never depend on Home Assistant or a computer.
class HomeScreenPickerView {
public:
    using ChooseFn = void (*)(RoomRemoteCore::HomeScreen choice, void* user);
    using BackFn = void (*)(void* user);

    // Builds the whole page under `parent` (fills it). `current` is the
    // choice marked "In use now".
    void build(lv_obj_t* parent, RoomRemoteCore::HomeScreen current, ChooseFn onChoose, BackFn onBack, void* user);

    // Moves the "In use now" mark (after a choice was applied).
    void setCurrent(RoomRemoteCore::HomeScreen current);

    void destroy();

private:
    static void cardEvent(lv_event_t* e);
    static void backEvent(lv_event_t* e);
    void paint();

    ChooseFn onChoose_ = nullptr;
    BackFn onBack_ = nullptr;
    void* user_ = nullptr;
    RoomRemoteCore::HomeScreen current_ = RoomRemoteCore::HomeScreen::Classic;

    struct Card {
        lv_obj_t* tile = nullptr;
        lv_obj_t* sub = nullptr;
        RoomRemoteCore::HomeScreen which = RoomRemoteCore::HomeScreen::Classic;
        HomeScreenPickerView* owner = nullptr;
    } cards_[2];
};
