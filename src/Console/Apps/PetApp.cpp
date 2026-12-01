#include "Console/Apps/PetApp.h"
#include "Console/UsageServer.h"
#include "QA/Menu.h" // LCD_GROUND / LCD_INK / LCD_ACCENT / LCD_OK / LCD_ERR / LCD_MUTED palette

namespace {
// Same 85% "trending hot" threshold TokenMeterApp's bar already uses for
// its red zone — one number, one meaning, reused rather than re-invented.
constexpr float WIRED_PROJECTED_PCT = 85.0f;
// Below this projected pace the day reads as genuinely idle, not just
// "calm" — chosen as the low-end mirror of the 85% high-end threshold.
constexpr float SLEEPING_PROJECTED_PCT = 15.0f;
constexpr uint32_t STALE_AFTER_MS = 5 * 60 * 1000;
} // namespace

PetState petStateFor(bool valid, float pctOfLimit, float projectedPctOfLimit) {
    if (!valid) return PetState::NoData;
    if (pctOfLimit >= 100.0f) return PetState::Sick;          // actually blown the cap
    if (projectedPctOfLimit >= WIRED_PROJECTED_PCT) return PetState::Wired;  // heavy day, trending hot
    if (projectedPctOfLimit < SLEEPING_PROJECTED_PCT) return PetState::Sleeping; // idle day
    return PetState::Awake;
}

void PetApp::onEnter(lv_obj_t* parent) {
    lv_obj_set_flex_flow(parent, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(parent, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_all(parent, 8, 0);
    lv_obj_set_style_bg_color(parent, LCD_GROUND, 0);
    lv_obj_set_style_bg_opa(parent, LV_OPA_COVER, 0);

    faceLabel = lv_label_create(parent);
    lv_obj_set_style_text_font(faceLabel, &lv_font_montserrat_48, 0);
    lv_label_set_text(faceLabel, "?");

    moodLabel = lv_label_create(parent);
    lv_obj_set_style_text_color(moodLabel, LCD_MUTED, 0);
    lv_label_set_text(moodLabel, "");

    staleLabel = lv_label_create(parent);
    lv_obj_set_style_text_color(staleLabel, LCD_MUTED, 0);
    lv_label_set_text(staleLabel, "");

    lastState = PetState::NoData;
}

void PetApp::onExit() {
    faceLabel = moodLabel = staleLabel = nullptr;
}

void PetApp::render(PetState state, float pctOfLimit) {
    // Placeholder text sprites — see header comment. Faces + colors are the
    // "art" until a real sprite pass lands; the state itself is real.
    const char* face = "?";
    const char* mood = "";
    lv_color_t color = LCD_MUTED;

    switch (state) {
        case PetState::NoData:
            face = "( . )";
            mood = "not born yet - waiting for host push";
            color = LCD_MUTED;
            break;
        case PetState::Sleeping:
            face = "( - . - ) zzz";
            mood = "idle day, sleeping";
            color = LCD_MUTED;
            break;
        case PetState::Awake:
            face = "( ^ . ^ )";
            mood = "ticking along";
            color = LCD_OK;
            break;
        case PetState::Wired:
            face = "( O . O )!!";
            mood = "heavy day, wired";
            color = LCD_ACCENT;
            break;
        case PetState::Sick:
            face = "( x . x )";
            mood = "blew the limit, sick";
            color = LCD_ERR;
            break;
    }

    // A smooth transition, not a hard cut: only re-animate when the state
    // actually changed, so onTick() calls in between don't restart it.
    if (state != lastState) {
        lv_obj_set_style_text_color(faceLabel, color, 0);
        lv_anim_t a;
        lv_anim_init(&a);
        lv_anim_set_var(&a, faceLabel);
        lv_anim_set_values(&a, LV_OPA_30, LV_OPA_COVER);
        lv_anim_set_time(&a, 300);
        lv_anim_set_exec_cb(&a, [](void* obj, int32_t v) {
            lv_obj_set_style_text_opa((lv_obj_t*)obj, (lv_opa_t)v, 0);
        });
        lv_anim_start(&a);
        lastState = state;
    }

    lv_label_set_text(faceLabel, face);
    lv_obj_set_style_text_color(moodLabel, color, 0);

    char buf[48];
    if (pctOfLimit >= 0 && state != PetState::NoData) {
        snprintf(buf, sizeof(buf), "%s (%.0f%% of limit)", mood, pctOfLimit);
        lv_label_set_text(moodLabel, buf);
    } else {
        lv_label_set_text(moodLabel, mood);
    }
}

void PetApp::onTick() {
    if (!faceLabel) return; // not the active app

    const UsageSnapshot& s = UsageServer::latest();
    PetState state = petStateFor(s.valid, s.pctOfLimit, s.projectedPctOfLimit);
    render(state, s.valid ? s.pctOfLimit : -1.0f);

    // Same always-visible "updated N minutes ago" convention as the other
    // two apps (Nexus 2d320f39 P2 AC3) — the pet keeps its last mood with
    // no host connected instead of going blank.
    if (!s.valid) {
        lv_label_set_text(staleLabel, "");
        return;
    }
    uint32_t age = millis() - s.receivedAtMs;
    uint32_t minutes = age / 60000;
    char buf[32];
    snprintf(buf, sizeof(buf), minutes == 0 ? "updated <1 min ago" : "updated %lu min ago", (unsigned long)minutes);
    lv_label_set_text(staleLabel, buf);
    lv_obj_set_style_text_color(staleLabel, age > STALE_AFTER_MS ? LCD_ERR : LCD_MUTED, 0);
}
