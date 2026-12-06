#include "Console/WiFiProvisioning.h"

#include <Arduino.h>
#include <WiFi.h>
#include <DNSServer.h>
#include <WebServer.h>
#include <Preferences.h>
#include "Console/AuthToken.h"
#include "Console/UsageServer.h"
#include "Hardware/ResetLog.h"
#include "Hardware/Screen_Module.h"  // the shared `tft` instance

// Nexus b6278d97 (Kevin's typed-boot-log add-on): defined in
// console_main.cpp, which owns the boot splash and the shared `tft`
// instance this file also draws through. Forward-declared here rather
// than pulled in via a new header include because this is the ONLY call
// site in this file, and it's a no-op once the badge is past boot (the
// splash is gone, bootSplashLogTick() just redraws screen real-estate
// AppManager::init() has already overwritten by then — harmless, never
// reached from reopenSetupPortal()'s post-boot path since that only calls
// tryStationHandoffWhileApUp(), not tryConnect()).
void bootSplashLogTick();

namespace WiFiProvisioning {

namespace {

// NVS, not SD: a buyer's unit isn't guaranteed to have a card in it, and
// credentials saved here survive reboots/power loss just like SD would.
Preferences prefs;
constexpr const char* kNamespace = "wifi_cfg";
constexpr const char* kKeySsid = "ssid";
constexpr const char* kKeyPass = "pass";

constexpr const char* kApSsid = "BadgeConsole-Setup";
constexpr uint32_t kStationConnectTimeoutMs = 15000;
// Nexus 4c522109 (spec A2): "after N failed attempts, offer the setup AP
// automatically" — N=2 rather than 1, so a single slow/flaky reconnect
// (router rebooting at the same moment as the badge) doesn't flip a
// correctly-provisioned unit into setup mode on its own.
constexpr uint8_t kBootConnectAttempts = 2;
// Nexus ae06dfe9 (Codex PR #38 P1): once begin() falls into the captive
// portal after kBootConnectAttempts fail, it used to serve the setup AP
// forever with no further attempt at the saved network — a temporary
// outage longer than this (e.g. the router rebooting a bit slower than
// NetWatchdog's own 5-minute recovery reboot) stranded an already-
// provisioned console in setup mode until someone physically intervened.
constexpr uint32_t kStationRetryIntervalMs = 60000;
const IPAddress kApIp(192, 168, 4, 1);
const IPAddress kApSubnet(255, 255, 255, 0);

DNSServer dnsServer;
WebServer portal(80);

bool tryConnect(const String& ssid, const String& password, uint32_t timeoutMs) {
    if (ssid.isEmpty()) return false;
    WiFi.mode(WIFI_STA);
    WiFi.begin(ssid.c_str(), password.c_str());
    uint32_t start = millis();
    while (WiFi.status() != WL_CONNECTED && millis() - start < timeoutMs) {
        delay(250);
        // Nexus b6278d97: advances the boot log's typewriter reveal for
        // the active "> wifi ..." line while this real step is still
        // running, at no added boot cost — see the comment above.
        bootSplashLogTick();
    }
    return WiFi.status() == WL_CONNECTED;
}

// Same probe as tryConnect(), but in WIFI_AP_STA so the setup AP/portal
// keeps serving anyone physically at the badge while this runs in the
// background. Reverts cleanly to AP-only on failure so the portal is
// undisturbed; the only visible effect of success is the ESP.restart()
// the caller does next.
bool tryStationHandoffWhileApUp(const String& ssid, const String& password, uint32_t timeoutMs) {
    if (ssid.isEmpty()) return false;
    WiFi.mode(WIFI_AP_STA);
    WiFi.begin(ssid.c_str(), password.c_str());
    uint32_t start = millis();
    while (WiFi.status() != WL_CONNECTED && millis() - start < timeoutMs) {
        delay(50);
    }
    bool ok = WiFi.status() == WL_CONNECTED;
    if (!ok) {
        WiFi.disconnect();
        WiFi.mode(WIFI_AP);
    }
    return ok;
}

const char kPortalPage[] PROGMEM = R"HTML(
<!DOCTYPE html><html><head><meta name="viewport" content="width=device-width,initial-scale=1">
<title>Badge Console Setup</title>
<style>body{font-family:sans-serif;max-width:420px;margin:2em auto;padding:0 1em}
input{width:100%;padding:.5em;margin:.4em 0;box-sizing:border-box}
button{width:100%;padding:.6em;margin-top:.8em}
code{background:#eee;padding:.2em .4em;word-break:break-all}</style></head><body>
<h2>Connect your badge console</h2>
<form method="POST" action="/save">
<label>Wi-Fi network name (SSID)</label>
<input name="ssid" required maxlength="32">
<label>Password</label>
<input name="password" type="password" maxlength="64">
<button type="submit">Connect</button>
</form>
<h3>Card push token</h3>
<p>This badge holds no API credentials — the host you point at it does.
It only accepts <code>POST /cards</code> (and the deprecated
<code>POST /usage</code>) with this token in an <code>X-Auth-Token</code>
header. Copy it into your host-side pusher's config now, you won't see
this page again until you reconnect to this Wi-Fi network.</p>
<p><code>%AUTH_TOKEN%</code></p>
</body></html>
)HTML";

void handleRoot() {
    String page(kPortalPage);
    page.replace("%AUTH_TOKEN%", AuthToken::get());
    portal.send(200, "text/html", page);
}

// Plain-text token endpoint for scripted provisioning (e.g. a setup
// script that curls this once instead of a human copy-pasting from the
// HTML form above).
void handleTokenGet() {
    portal.send(200, "text/plain", AuthToken::get());
}

// Any of these paths being hit means a phone/OS is probing for a captive
// portal — send them all to the same form instead of a 404, or the OS
// won't surface the "sign in to network" prompt at all.
void handleCaptiveProbe() {
    handleRoot();
}

void handleSave() {
    if (portal.method() != HTTP_POST) {
        portal.send(405, "text/plain", "POST only");
        return;
    }
    String ssid = portal.arg("ssid");
    String password = portal.arg("password");
    if (ssid.isEmpty()) {
        portal.send(400, "text/plain", "SSID required");
        return;
    }

    portal.send(200, "text/html",
        "<html><body><h3>Saved. Rebooting and connecting&hellip;</h3>"
        "<p>If this doesn't connect within a minute, reopen this Wi-Fi "
        "network's setup page and try again.</p></body></html>");
    delay(200); // let the response flush before we tear the AP down

    prefs.begin(kNamespace, false);
    prefs.putString(kKeySsid, ssid);
    prefs.putString(kKeyPass, password);
    prefs.end();

    delay(300);
    ResetLog::record("wifi-reprovision");
    ESP.restart();
}

// Nexus 71d79183: real hardware showed a BLANK WHITE SCREEN here with no
// instructions at all - LVGL had initialized the display but nothing had
// drawn to it yet, so whoever is setting up the unit has no idea an AP
// exists, let alone its name. Raw TFT draw, same pattern OTA's indicate_*
// functions use (Screen_Module.h's shared `tft`, already rotated). This now
// overwrites the boot splash console_main.cpp's setup() draws before this
// runs (Nexus f43f153a) — intentional, since a buyer who needs this screen
// needs these concrete instructions more than the splash.
void showSetupScreen() {
    tft.fillScreen(TFT_BLACK);
    tft.setTextColor(TFT_WHITE, TFT_BLACK);
    tft.setTextDatum(MC_DATUM);

    tft.setTextSize(2);
    tft.drawString("WI-FI SETUP", tft.width() / 2, 30);

    tft.setTextSize(1);
    tft.drawString("1. On your phone, join Wi-Fi network:", tft.width() / 2, 70);
    tft.setTextSize(2);
    tft.drawString(kApSsid, tft.width() / 2, 95);

    tft.setTextSize(1);
    tft.drawString("2. A setup page should open on its own.", tft.width() / 2, 135);
    tft.drawString("If not, open a browser to:", tft.width() / 2, 155);
    tft.setTextSize(2);
    tft.drawString("192.168.4.1", tft.width() / 2, 180);

    tft.setTextSize(1);
    tft.drawString("3. Enter your Wi-Fi name and password.", tft.width() / 2, 220);
}

// retrySavedNetwork is true only for the boot-time "ran out of connect
// attempts" path (begin()) — never for reopenSetupPortal()'s explicit
// "set up Wi-Fi again" action, which must not reboot out from under
// someone mid-setup just because their *old* network happens to come
// back during it.
void runCaptivePortal(bool retrySavedNetwork) {
    // Nexus 4c522109: reopenSetupPortal() can call this while the badge is
    // already online — UsageServer already holds a listener on this same
    // port 80. Release it first, or portal.begin() below can't bind and
    // the setup page never comes up. Switching to AP mode drops the
    // station link anyway, so there is nothing left for UsageServer to
    // serve; the only way out of the loop below is the reboot handleSave()
    // triggers, so there's no "resume UsageServer afterward" case to handle.
    UsageServer::stop();

    WiFi.mode(WIFI_AP);
    WiFi.softAPConfig(kApIp, kApIp, kApSubnet);
    WiFi.softAP(kApSsid);

    showSetupScreen();

    dnsServer.start(53, "*", kApIp);

    portal.on("/", handleRoot);
    portal.on("/token", HTTP_GET, handleTokenGet);
    portal.on("/save", HTTP_POST, handleSave);
    // Common captive-portal detection endpoints (Android, iOS/macOS, Windows).
    portal.on("/generate_204", handleCaptiveProbe);
    portal.on("/gen_204", handleCaptiveProbe);
    portal.on("/hotspot-detect.html", handleCaptiveProbe);
    portal.on("/ncsi.txt", handleCaptiveProbe);
    portal.on("/connecttest.txt", handleCaptiveProbe);
    portal.onNotFound(handleCaptiveProbe);
    portal.begin();

    String savedSsid, savedPass;
    if (retrySavedNetwork) {
        prefs.begin(kNamespace, true);
        savedSsid = prefs.getString(kKeySsid, "");
        savedPass = prefs.getString(kKeyPass, "");
        prefs.end();
    }
    uint32_t lastRetryMs = millis();

    // Serves forever: handleSave() reboots the device on a valid submit.
    // Nexus ae06dfe9 (Codex PR #38 P1): if retrySavedNetwork, that's no
    // longer the ONLY way out — the saved network coming back also exits,
    // via ESP.restart() below, so a temporary outage doesn't strand an
    // already-provisioned console here until someone intervenes.
    while (true) {
        dnsServer.processNextRequest();
        portal.handleClient();
        if (retrySavedNetwork && millis() - lastRetryMs >= kStationRetryIntervalMs) {
            lastRetryMs = millis();
            if (tryStationHandoffWhileApUp(savedSsid, savedPass, 8000)) {
                ESP.restart();
            }
        }
        delay(2);
    }
}

} // namespace

void begin() {
    prefs.begin(kNamespace, true);
    String savedSsid = prefs.getString(kKeySsid, "");
    String savedPass = prefs.getString(kKeyPass, "");
    prefs.end();

    for (uint8_t attempt = 0; attempt < kBootConnectAttempts; attempt++) {
        if (tryConnect(savedSsid, savedPass, kStationConnectTimeoutMs)) {
            return;
        }
    }

    runCaptivePortal(!savedSsid.isEmpty());
}

void reopenSetupPortal() {
    runCaptivePortal(false);
}

bool savedCredentials(String& outSsid, String& outPassword) {
    prefs.begin(kNamespace, true);
    String ssid = prefs.getString(kKeySsid, "");
    String pass = prefs.getString(kKeyPass, "");
    prefs.end();
    if (ssid.isEmpty()) return false;
    outSsid = ssid;
    outPassword = pass;
    return true;
}

void persistCredentials(const String& ssid, const String& password) {
    prefs.begin(kNamespace, false);
    prefs.putString(kKeySsid, ssid);
    prefs.putString(kKeyPass, password);
    prefs.end();
}

void clearPersisted() {
    prefs.begin(kNamespace, false);
    prefs.clear();
    prefs.end();
}

} // namespace WiFiProvisioning
