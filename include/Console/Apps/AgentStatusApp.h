#pragma once
#include "Console/IApp.h"

// App 2: agent status. Which agents are running, what shipped today, what
// is failing — fed by ops/badge_agent_status_pusher.mjs via
// AgentStatusServer. Nobody sells this; Badge Pirates actually lives it.
class AgentStatusApp : public IApp {
public:
    void onEnter(lv_obj_t* parent) override;
    void onExit() override;
    void onTick() override;
    const char* name() const override { return "Agent Status"; }

private:
    lv_obj_t* runningLabel = nullptr;
    lv_obj_t* shippedLabel = nullptr;
    lv_obj_t* failingLabel = nullptr;
    lv_obj_t* staleLabel = nullptr;
};
