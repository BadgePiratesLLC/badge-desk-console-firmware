#pragma once
#include "Console/IApp.h"
#include "Console/RoomRemoteCore.h"
#include "Console/RoomRemoteView.h"

// The TV Room remote as a console app (Nexus 3844dcbc). Chosen as the home
// screen in Settings > Display > Home screen; Classic tiles stay one tap away
// there. Draws RoomRemoteView from a RemoteModel kept up to date from
// RoomRemoteLink (Home Assistant over Wi-Fi, no computer needed), and sends
// button taps through ActionWorker so the touch loop never waits on the network.
class RoomRemoteApp : public IApp {
public:
    void onEnter(lv_obj_t* parent) override;
    void onExit() override;
    void onTick() override;
    bool fullScreen() const override { return true; }
    const char* name() const override { return "TV Room"; }

private:
    static void touchCb(RoomRemoteCore::Ctl ctl, bool pressed, void* user);
    void onTap(RoomRemoteCore::Ctl ctl);
    void pollResults(uint32_t now);
    void refreshModel(uint32_t now);
    void startBack10(uint32_t now);

    RoomRemoteView view_;
    RoomRemoteCore::RemoteModel model_;
    RoomRemoteCore::RemoteModel lastDrawn_;
    bool haveDrawn_ = false;
    bool entered_ = false;
    lv_obj_t* root_ = nullptr;
    uint32_t lastRefreshMs_ = 0;

    // Play/Pause and lights: "Waiting..." after a send, back to Unknown after 5 s with no answer.
    uint32_t playWaitSince_ = 0;
    uint32_t lightWaitSince_[RoomRemoteCore::LIGHT_COUNT] = { 0, 0, 0 };
    RoomRemoteCore::Light lightBefore_[RoomRemoteCore::LIGHT_COUNT] = {
        RoomRemoteCore::Light::Unknown, RoomRemoteCore::Light::Unknown, RoomRemoteCore::Light::Unknown };
    bool lightUnknownHold_[RoomRemoteCore::LIGHT_COUNT] = { false, false, false };
    RoomRemoteCore::Play playBefore_ = RoomRemoteCore::Play::Idle;

    // Back 10 state machine: it only claims what the TV did.
    enum class SkipBack : uint8_t { Idle, SentWaitResult, WaitRefreshDue, WaitRefreshResult, ShowFail };
    SkipBack b10_ = SkipBack::Idle;
    uint32_t b10SentMs_ = 0;
    uint32_t b10RefreshDueMs_ = 0;
    uint32_t b10FailUntilMs_ = 0;
    int b10PosBefore_ = -1;
    bool b10WasPlaying_ = false;
};
