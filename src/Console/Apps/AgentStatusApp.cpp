#include "Console/Apps/AgentStatusApp.h"
#include "Console/AgentStatusServer.h"
#include "QA/Menu.h" // LCD_GROUND / LCD_INK / LCD_ACCENT / LCD_OK / LCD_ERR / LCD_MUTED palette

namespace {
// Mirrors TokenMeterApp's STALE_AFTER_MS — the host pusher's own default
// interval is 60s, so five missed pushes in a row means the host is gone,
// not just a slow poll.
constexpr uint32_t STALE_AFTER_MS = 5 * 60 * 1000;
} // namespace

void AgentStatusApp::onEnter(lv_obj_t* parent) {
    lv_obj_set_flex_flow(parent, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_all(parent, 8, 0);
    lv_obj_set_style_pad_row(parent, 6, 0);
    lv_obj_set_style_bg_color(parent, LCD_GROUND, 0);
    lv_obj_set_style_bg_opa(parent, LV_OPA_COVER, 0);

    runningLabel = lv_label_create(parent);
    lv_obj_set_style_text_color(runningLabel, LCD_INK, 0);
    lv_label_set_long_mode(runningLabel, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(runningLabel, lv_pct(100));
    lv_label_set_text(runningLabel, "running: --");

    shippedLabel = lv_label_create(parent);
    lv_obj_set_style_text_font(shippedLabel, &lv_font_montserrat_28, 0);
    lv_obj_set_style_text_color(shippedLabel, LCD_OK, 0);
    lv_label_set_text(shippedLabel, "shipped today: --");

    failingLabel = lv_label_create(parent);
    lv_obj_set_style_text_font(failingLabel, &lv_font_montserrat_28, 0);
    lv_obj_set_style_text_color(failingLabel, LCD_INK, 0);
    lv_label_set_text(failingLabel, "failing: --");

    staleLabel = lv_label_create(parent);
    lv_obj_set_style_text_color(staleLabel, LCD_ERR, 0);
    lv_label_set_text(staleLabel, "");
}

void AgentStatusApp::onExit() {
    runningLabel = shippedLabel = failingLabel = staleLabel = nullptr;
}

void AgentStatusApp::onTick() {
    if (!runningLabel) return; // not the active app

    const AgentStatusSnapshot& s = AgentStatusServer::latest();

    if (!s.valid) {
        lv_label_set_text(runningLabel, "running: --");
        lv_label_set_text(shippedLabel, "shipped today: --");
        lv_label_set_text(failingLabel, "failing: --");
        lv_label_set_text(staleLabel, "waiting for host push...");
        return;
    }

    char buf[160];
    if (s.runningAgentCount == 0) {
        snprintf(buf, sizeof(buf), "running: none right now");
    } else {
        int n = snprintf(buf, sizeof(buf), "running: ");
        for (uint8_t i = 0; i < s.runningAgentCount && n < (int)sizeof(buf) - 1; i++) {
            n += snprintf(buf + n, sizeof(buf) - n, "%s%s", s.runningAgents[i],
                           (i + 1 < s.runningAgentCount) ? ", " : "");
        }
    }
    lv_label_set_text(runningLabel, buf);

    if (s.shippedToday >= 0) {
        snprintf(buf, sizeof(buf), "shipped today: %ld", (long)s.shippedToday);
    } else {
        snprintf(buf, sizeof(buf), "shipped today: n/a");
    }
    lv_label_set_text(shippedLabel, buf);

    if (s.failingCount >= 0) {
        snprintf(buf, sizeof(buf), "failing: %ld", (long)s.failingCount);
        lv_obj_set_style_text_color(failingLabel, s.failingCount > 0 ? LCD_ERR : LCD_OK, 0);
    } else {
        snprintf(buf, sizeof(buf), "failing: n/a");
        lv_obj_set_style_text_color(failingLabel, LCD_MUTED, 0);
    }
    lv_label_set_text(failingLabel, buf);

    // Always shown, not just once stale — a desk object with last-known
    // values and no host connected must still say when it last heard from
    // one, or it reads as broken instead of "caught up as of."
    uint32_t age = millis() - s.receivedAtMs;
    uint32_t minutes = age / 60000;
    snprintf(buf, sizeof(buf), minutes == 0 ? "updated <1 min ago" : "updated %lu min ago", (unsigned long)minutes);
    lv_label_set_text(staleLabel, buf);
    lv_obj_set_style_text_color(staleLabel, age > STALE_AFTER_MS ? LCD_ERR : LCD_MUTED, 0);
}
