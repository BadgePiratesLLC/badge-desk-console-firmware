#pragma once
#include "Console/IApp.h"

// App 3: the pet. Kevin's Tamagotchi idea (Nexus 2d320f39, Badge desk
// console P2), fed by token burn. It is a joke that is also an honest
// gauge — every state below is a pure function of UsageServer's numbers,
// never randomized or timer-driven idle animation logic pretending to be
// mood. See petStateFor() for the thresholds.
//
// Sprite art here is placeholder shapes + text (no artist pass has run
// against this ticket yet — see Nexus 2d320f39 comments). The state
// machine and transitions are real; swap PetApp::render()'s drawing calls
// for real sprite frames when art lands, nothing else changes.
enum class PetState {
    NoData,   // host has never pushed — pet hasn't been "born" yet
    Sleeping, // idle day: negligible burn, nothing projected
    Awake,    // normal day: some burn, well under the cap
    Wired,    // heavy day: burn rate projects near/over the cap
    Sick,     // blown the limit this cycle
};

// Pure function: given the same UsageServer numbers, always the same
// state. Exposed standalone so it's unit-testable off-device.
PetState petStateFor(bool valid, float pctOfLimit, float projectedPctOfLimit);

class PetApp : public IApp {
public:
    void onEnter(lv_obj_t* parent) override;
    void onExit() override;
    void onTick() override;
    const char* name() const override { return "The Pet"; }

private:
    void render(PetState state, float pctOfLimit);

    lv_obj_t* faceLabel = nullptr;
    lv_obj_t* moodLabel = nullptr;
    lv_obj_t* staleLabel = nullptr;
    PetState lastState = PetState::NoData;
};
