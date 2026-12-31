#include "Console/Apps/RoomRemoteApp.h"
#include "Console/ActionWorker.h"
#include "Console/AppManager.h"
#include "Console/CardStore.h"
#include "Console/ConsoleClock.h"
#include "Console/RoomRemoteLink.h"
#include "Console/SleepManager.h"
#include <Arduino.h>
#include <time.h>
#include <string.h>
#include <stdio.h>

using namespace RoomRemoteCore;

namespace {
constexpr uint32_t REFRESH_EVERY_MS = 250;
constexpr uint32_t WAIT_TIMEOUT_MS = 5000;     // Kare: revert to unknown after 5 s with no answer
constexpr uint32_t DIDNT_WORK_SHOW_MS = 2000;  // Kare: amber "Didn't work" for 2 s
constexpr uint32_t B10_CHECK_AFTER_MS = 1500;  // give the app time to move before reading the position again

void fillClockAndWeather(RemoteModel& m) {
    ConsoleClock::formatTime(m.clock, sizeof(m.clock));
    time_t now = time(nullptr);
    if (now > 1700000000) {
        struct tm lt;
        localtime_r(&now, &lt);
        strftime(m.date, sizeof(m.date), "%A, %b %d", &lt);
    } else {
        m.date[0] = '\0';
    }
    m.haveWeather = false;
    for (size_t i = 0; i < CardStore::count(); i++) {
        const CardStore::Card* c = CardStore::at(i);
        if (c && !strcmp(c->id, "weather:home") && !CardStore::isExpired(*c, millis())) {
            m.tempF = atoi(c->value);
            m.haveWeather = true;
            break;
        }
    }
    int hour = 0;
    m.night = SleepManager::inNightWindow() && ConsoleClock::currentHour24(hour);
}
} // namespace

void RoomRemoteApp::onEnter(lv_obj_t* parent) {
    root_ = parent;
    model_ = RemoteModel();
    haveDrawn_ = false;
    b10_ = SkipBack::Idle;
    playWaitSince_ = 0;
    for (int i = 0; i < LIGHT_COUNT; i++) { lightWaitSince_[i] = 0; lightUnknownHold_[i] = false; }
    view_.build(parent, touchCb, this);
    entered_ = true;
    refreshModel(millis());
    view_.render(model_);
    lastDrawn_ = model_;
    haveDrawn_ = true;
}

void RoomRemoteApp::onExit() {
    entered_ = false;
    view_.destroy();
    root_ = nullptr;
}

void RoomRemoteApp::touchCb(Ctl ctl, bool pressed, void* user) {
    RoomRemoteApp* self = static_cast<RoomRemoteApp*>(user);
    if (!self || !self->entered_) return;
    SleepManager::noteActivity();
    if (!pressed) self->onTap(ctl);
}

void RoomRemoteApp::startBack10(uint32_t now) {
    b10PosBefore_ = RoomRemoteLink::positionNowS();
    b10WasPlaying_ = model_.play == Play::Playing;
    b10SentMs_ = now;
    if (!ActionWorker::submitRemote((uint8_t)RoomRemoteLink::Action::Back10)) {
        b10_ = SkipBack::ShowFail;
        b10FailUntilMs_ = now + DIDNT_WORK_SHOW_MS;
        return;
    }
    b10_ = SkipBack::SentWaitResult;
}

void RoomRemoteApp::onTap(Ctl ctl) {
    uint32_t now = millis();
    switch (ctl) {
        case Ctl::Gear:
            AppManager::openSettingsFromRemote();
            return;
        case Ctl::Arrow:
            return; // Shop page is a sketch only (Kare); not built yet, so the arrow does nothing
        default:
            break;
    }
    if (!tapAllowed(model_, ctl)) return;

    switch (ctl) {
        case Ctl::PlayPause:
            playBefore_ = model_.play;
            if (ActionWorker::submitRemote((uint8_t)RoomRemoteLink::Action::PlayPause)) playWaitSince_ = now ? now : 1;
            break;
        case Ctl::Skip:
            ActionWorker::submitRemote((uint8_t)RoomRemoteLink::Action::Skip);
            break;
        case Ctl::VolUp:
            ActionWorker::submitRemote((uint8_t)RoomRemoteLink::Action::VolUp);
            break;
        case Ctl::VolDown:
            ActionWorker::submitRemote((uint8_t)RoomRemoteLink::Action::VolDown);
            break;
        case Ctl::Light0:
        case Ctl::Light1:
        case Ctl::Light2: {
            int i = (int)ctl - (int)Ctl::Light0;
            lightBefore_[i] = model_.lights[i];
            lightUnknownHold_[i] = false;
            auto act = (RoomRemoteLink::Action)((int)RoomRemoteLink::Action::Light0 + i);
            if (ActionWorker::submitRemote((uint8_t)act)) lightWaitSince_[i] = now ? now : 1;
            break;
        }
        case Ctl::Back10:
            if (b10_ == SkipBack::Idle) startBack10(now);
            break;
        default:
            break;
    }
}

void RoomRemoteApp::pollResults(uint32_t now) {
    ActionWorker::Result r;
    while (ActionWorker::poll(r)) {
        if (strncmp(r.cardId, "rr:", 3) != 0) continue;
        int action = atoi(r.cardId + 3);
        if (action == (int)RoomRemoteLink::Action::Back10) {
            if (b10_ != SkipBack::SentWaitResult) continue;
            if (!r.ok) {
                b10_ = SkipBack::ShowFail;
                b10FailUntilMs_ = now + DIDNT_WORK_SHOW_MS;
            } else if (b10PosBefore_ < 0) {
                b10_ = SkipBack::Idle; // the app reports no position: we cannot tell, so say nothing
            } else {
                b10_ = SkipBack::WaitRefreshDue;
                b10RefreshDueMs_ = now + B10_CHECK_AFTER_MS;
            }
        } else if (action == (int)RoomRemoteLink::Action::RefreshMedia) {
            if (b10_ != SkipBack::WaitRefreshResult) continue;
            int pos = RoomRemoteLink::positionNowS();
            int elapsedS = (int)((now - b10SentMs_) / 1000);
            int worked = back10SeekWorked(b10PosBefore_, pos, elapsedS, b10WasPlaying_);
            if (worked == 0) {
                b10_ = SkipBack::ShowFail;
                b10FailUntilMs_ = now + DIDNT_WORK_SHOW_MS;
            } else {
                b10_ = SkipBack::Idle; // worked, or cannot tell: never a success tick
            }
        } else if (!r.ok) {
            // A failed Play/Pause/light call: stop showing "Waiting..." now.
            if (action == (int)RoomRemoteLink::Action::PlayPause) playWaitSince_ = 0;
            if (action >= (int)RoomRemoteLink::Action::Light0 && action <= (int)RoomRemoteLink::Action::Light2)
                lightWaitSince_[action - (int)RoomRemoteLink::Action::Light0] = 0;
        }
    }
}

void RoomRemoteApp::refreshModel(uint32_t now) {
    RoomRemoteLink::snapshot(model_);
    fillClockAndWeather(model_);

    // Play/Pause waiting: until the TV's state changes, or 5 s pass.
    if (playWaitSince_) {
        if (model_.play != playBefore_ || now - playWaitSince_ > WAIT_TIMEOUT_MS) playWaitSince_ = 0;
    }
    model_.playWaiting = playWaitSince_ != 0 && model_.link == Link::Ok;

    for (int i = 0; i < LIGHT_COUNT; i++) {
        if (lightWaitSince_[i]) {
            bool changed = model_.lights[i] != lightBefore_[i] && model_.lights[i] != Light::Unknown;
            if (changed) lightWaitSince_[i] = 0;
            else if (now - lightWaitSince_[i] > WAIT_TIMEOUT_MS) {
                lightWaitSince_[i] = 0;
                lightUnknownHold_[i] = true; // no answer: show "?" instead of guessing
            }
        }
        if (lightUnknownHold_[i] && model_.lights[i] != lightBefore_[i] && model_.lights[i] != Light::Unknown)
            lightUnknownHold_[i] = false;
        model_.lightWaiting[i] = lightWaitSince_[i] != 0;
        if (lightUnknownHold_[i]) model_.lights[i] = Light::Unknown;
    }

    // Back 10 tile.
    switch (b10_) {
        case SkipBack::SentWaitResult:
        case SkipBack::WaitRefreshDue:
        case SkipBack::WaitRefreshResult:
            model_.back10 = Back10Look::Waiting;
            if (now - b10SentMs_ > WAIT_TIMEOUT_MS) b10_ = SkipBack::Idle; // never stay in "Waiting..."
            break;
        case SkipBack::ShowFail:
            model_.back10 = Back10Look::DidntWork;
            if ((int32_t)(now - b10FailUntilMs_) >= 0) b10_ = SkipBack::Idle;
            break;
        case SkipBack::Idle:
            model_.back10 = back10IdleLook(model_.app);
            break;
    }
    if (b10_ == SkipBack::Idle && model_.back10 == Back10Look::Waiting) model_.back10 = back10IdleLook(model_.app);
}

void RoomRemoteApp::onTick() {
    if (!entered_) return;
    uint32_t now = millis();
    pollResults(now);
    if (b10_ == SkipBack::WaitRefreshDue && (int32_t)(now - b10RefreshDueMs_) >= 0) {
        if (ActionWorker::submitRemote((uint8_t)RoomRemoteLink::Action::RefreshMedia)) b10_ = SkipBack::WaitRefreshResult;
        else b10_ = SkipBack::Idle;
    }
    if (now - lastRefreshMs_ < REFRESH_EVERY_MS) return;
    lastRefreshMs_ = now;
    refreshModel(now);
    if (!haveDrawn_ || memcmp(&model_, &lastDrawn_, sizeof(RemoteModel)) != 0) {
        view_.render(model_);
        lastDrawn_ = model_;
        haveDrawn_ = true;
    }
}
