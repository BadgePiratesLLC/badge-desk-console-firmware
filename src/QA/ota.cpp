#include "QA/ota.hpp"
#include "Hardware/BadgeVersion.h"
#include "Hardware/ResetLog.h"
#include "esp_system.h"
#include "esp_task_wdt.h"
#include <atomic>

/*
 * BadgePirates OTA updater
 * Handles WiFi updates
 */

// The code here will change badge-to-badge
#pragma region Indication Code

#include <Update.h>
#include <Preferences.h>
#include <WiFiClientSecure.h>
#include <mbedtls/sha256.h>
#include <mbedtls/pk.h>
#include "QA/ota_pubkey.h"
#include "Hardware/Screen_Module.h"   // provides the one shared `tft`

// Bar width is a fraction of the REAL panel width (tft.width(), post-
// rotation) rather than a second hardcoded 240 - that hardcoding next to a
// rotation bug is exactly how the old screen looked "fine" in testing
// (BAR_W happened to fit inside the un-rotated 240 that was actually
// painted) while still being wrong. See console_main.cpp's
// setScreenRotation() comment for the actual bug (Nexus 08cd37a2).
static const int BAR_H = 22;

// Mirrors QA/Menu.h's LCD_* palette by value, under an OTA_-prefixed name
// rather than the real LCD_GROUND_HEX/etc macros - ota.hpp pulls in
// Includes.h (for HTTPClient/ESP32httpUpdate), which drags in QA/Menu.h
// transitively, so those macros ARE already visible here, just not safely
// reusable as plain identifiers: reusing the LCD_*_HEX names in a `static
// const uint32_t` next to them fails to compile (the macro expands first).
// Keep these in sync by hand if the palette ever changes.
static const uint32_t OTA_GROUND_HEX = 0x121417;
static const uint32_t OTA_ACCENT_HEX = 0x2F81F7;
static const uint32_t OTA_INK_HEX    = 0xE9ECEF;
static const uint32_t OTA_ERR_HEX    = 0xFF453A;

static uint16_t rgb(uint32_t hex) {
    return tft.color565((hex >> 16) & 0xFF, (hex >> 8) & 0xFF, hex & 0xFF);
}

// Same header height AppManager.cpp's app-switcher chrome uses, so the OTA
// screen reads as the same device, not a different app bolted on.
static const int HEADER_H = 28;

static void draw_header(const char* title) {
    const int w = tft.width();
    tft.fillRect(0, 0, w, HEADER_H, rgb(OTA_ACCENT_HEX));
    tft.setTextDatum(MC_DATUM);
    tft.setTextColor(rgb(OTA_INK_HEX), rgb(OTA_ACCENT_HEX));
    tft.setTextSize(2);
    tft.drawString(title, w / 2, HEADER_H / 2);
}

int OTA::isWifiAvailable() {
    if (WiFi.status() == WL_CONNECTED) {
        return 1;  // WiFi is available
    } else {
        return 0;  // WiFi is not available
    }
}

void OTA::indicate_start(){
    char countdown[2];
    tft.fillScreen(TFT_BLACK);
    tft.setTextDatum(MC_DATUM); 
    tft.drawString("STARTING", tft.width() / 2, (tft.height() / 2) - 40);
    tft.drawString("UPDATE IN", tft.width() / 2, (tft.height() / 2));
    delay(1000);

    tft.setTextSize(6);
    for (int i = 3; i > 0; i--) {
        tft.fillScreen(TFT_BLACK);
        sprintf(countdown, "%d", i);
        tft.drawString(countdown, tft.width() / 2, (tft.height() / 2) - 40);
        delay(1000);
    }
    tft.setTextSize(3);
}

void OTA::indicate_wifi_connected(){
    tft.fillScreen(TFT_BLACK);
    tft.setTextDatum(MC_DATUM); 
    tft.drawString("WIFI", tft.width() / 2, (tft.height() / 2) - 40 );
    tft.drawString("CONNECTED", tft.width() / 2, (tft.height() / 2) );

}

void OTA::indicate_manifest_load(){
    tft.fillScreen(TFT_BLACK);
    tft.setTextDatum(MC_DATUM); 
    tft.drawString("MANIFEST", tft.width() / 2, (tft.height() / 2) - 40);
    tft.drawString("LOADED", tft.width() / 2, (tft.height() / 2));

}

// Bar geometry shared between indicate_updating() (draws the empty frame)
// and indicate_progress() (fills it) - computed fresh each call instead of
// cached, since both are rare, non-hot-path calls and this avoids a second
// place the two could disagree.
static void progressBarGeometry(int& bx, int& by, int& barW) {
    const int w = tft.width();
    const int h = tft.height();
    barW = (w * 3) / 4;
    bx = (w - barW) / 2;
    by = (h / 2) + 10;
}

void OTA::indicate_updating(const char* fromVersion, const char* toVersion){
    const int w = tft.width();
    const int h = tft.height();

    // Cover the WHOLE panel. tft is the shared instance Screen_Module.h
    // exports; as long as whoever calls setup() rotated it (see
    // console_main.cpp / main.cpp's setScreenRotation() calls) width()/
    // height() are the real panel dimensions post-rotation, not whatever the
    // driver's native portrait defaults were.
    tft.fillScreen(rgb(OTA_GROUND_HEX));
    draw_header("UPDATING");

    tft.setTextDatum(MC_DATUM);
    tft.setTextColor(rgb(OTA_ERR_HEX), rgb(OTA_GROUND_HEX));
    tft.setTextSize(2);
    tft.drawString("DO NOT POWER OFF", w / 2, HEADER_H + 24);

    tft.setTextColor(rgb(OTA_INK_HEX), rgb(OTA_GROUND_HEX));
    tft.setTextSize(1);
    char versionLine[48];
    snprintf(versionLine, sizeof(versionLine), "v%s to v%s", fromVersion, toVersion);
    tft.drawString(versionLine, w / 2, HEADER_H + 50);

    // Empty bar frame; indicate_progress() fills it.
    int bx, by, barW;
    progressBarGeometry(bx, by, barW);
    tft.drawRoundRect(bx - 2, by - 2, barW + 4, BAR_H + 4, 4, rgb(OTA_INK_HEX));

    (void)h;
}

// Draw download progress. Called from the Update library's progress callback,
// which fires during the blocking flash write - so this deliberately uses raw
// TFT rather than LVGL. Pumping LVGL while the app partition is being written
// is not somewhere to be clever.
void OTA::indicate_progress(int percent){
    static int lastPercent = -1;
    if (percent == lastPercent) return;   // the callback fires far more often than the display needs
    lastPercent = percent;
    if (percent < 0) percent = 0;
    if (percent > 100) percent = 100;

    const int w = tft.width();
    int bx, by, barW;
    progressBarGeometry(bx, by, barW);

    tft.fillRect(bx, by, (barW * percent) / 100, BAR_H, rgb(OTA_ACCENT_HEX));

    tft.setTextDatum(MC_DATUM);
    tft.setTextSize(2);
    tft.setTextColor(rgb(OTA_INK_HEX), rgb(OTA_GROUND_HEX));
    char buf[8];
    snprintf(buf, sizeof(buf), "%d%%", percent);
    tft.drawString(buf, w / 2, by + BAR_H + 20);
}

// Shown right before ESP.restart() once Update.end() has actually returned
// OK - there's a real gap there (flushing, the restart call itself) where a
// screen stuck on "41%" or gone blank reads as a hang, the one state this
// whole flow exists to avoid.
void OTA::indicate_restarting(){
    const int w = tft.width();
    tft.fillScreen(rgb(OTA_GROUND_HEX));
    draw_header("RESTARTING");
    tft.setTextDatum(MC_DATUM);
    tft.setTextColor(rgb(OTA_INK_HEX), rgb(OTA_GROUND_HEX));
    tft.setTextSize(2);
    tft.drawString("Restarting...", w / 2, tft.height() / 2);
}

// Nexus 81b2e91a: arduino-esp32 gives WiFiClientSecure a 120 s TLS handshake
// timeout by default. NetWatchdog arms a 20 s task watchdog on loop()'s task
// before setup() reaches the boot-time OTA check, so on a weak signal a slow
// handshake (or DNS retry) outlasted the watchdog and the console restarted
// mid-check (seen on the spare CC13, phase boot:ota, 2026-12-30). Every client
// here now gives up after kTlsHandshakeTimeoutS, which keeps a failed check a
// "continue boot" outcome instead of a watchdog restart. The remaining
// unbounded step is DNS (lwIP retries ~15 s); the 20 s watchdog is left alone
// on purpose (re-initialising it from here is not something the pinned IDF
// guarantees), and otaBootLoopGuardTripped() still stops a repeat.
constexpr unsigned long kTlsHandshakeTimeoutS = 8;

namespace {
// Separate from NVS namespaces used elsewhere (wifi_cfg, cards_cfg) -
// see WiFiProvisioning.cpp's kNamespace comment for why each persisted
// concern gets its own.
constexpr const char* kOtaPrefsNamespace = "ota_cfg";
constexpr const char* kKeyLastFlashedVersion = "last_flash";

// Called right before the restart that follows a successful flash, so the
// FIRST boot of the new image can tell "I was just OTA'd" apart from "I've
// been running this version a while" - otherwise that boot's
// checkOTABootSafe() just sees itself as already latest and there is no
// other record that an update happened at all.
void rememberJustFlashed(const String& version) {
    Preferences p;
    p.begin(kOtaPrefsNamespace, false);
    p.putString(kKeyLastFlashedVersion, version);
    p.end();
}
} // namespace

// One-shot: a match means this is the first read since rememberJustFlashed()
// ran for the version currently running, so report it and clear the flag.
// Any later call (next boot, or later this same boot) reports plain
// "up to date" again.
String OTA::otaStatusLine() {
    Preferences p;
    p.begin(kOtaPrefsNamespace, true);
    String lastFlashed = p.getString(kKeyLastFlashedVersion, "");
    p.end();

    if (lastFlashed.length() > 0 && lastFlashed == String(BADGE_VERSION)) {
        Preferences pw;
        pw.begin(kOtaPrefsNamespace, false);
        pw.remove(kKeyLastFlashedVersion);
        pw.end();
        return String("Updated to v") + BADGE_VERSION;
    }
    return String("Up to date (v") + BADGE_VERSION + ")";
}

// Error indicators
void OTA::indicate_error_wifi_unavailable(){
    tft.fillScreen(TFT_BLACK);
    tft.setTextDatum(MC_DATUM); 
    tft.drawString("WIFI SSID", tft.width() / 2, (tft.height() / 2) - 40);
    tft.drawString("NOT FOUND", tft.width() / 2, (tft.height() / 2));
}

void OTA::indicate_error_wifi_rejected(){
    tft.fillScreen(TFT_BLACK);
    tft.setTextDatum(MC_DATUM); 
    tft.drawString("WIFI FAILED", tft.width() / 2, (tft.height() / 2) - 40);
    tft.drawString("TO CONNECT", tft.width() / 2, (tft.height() / 2));
}

void OTA::indicate_error_download(){
    tft.fillScreen(TFT_BLACK);
    tft.setTextDatum(MC_DATUM); 
    tft.drawString("ERROR", tft.width() / 2, (tft.height() / 2) - 40);
    tft.drawString("DOWNLOADING", tft.width() / 2, (tft.height() / 2));
}

void OTA::indicate_error_latest_version(){
    tft.fillScreen(TFT_BLACK);
    tft.setTextDatum(MC_DATUM); 
    tft.drawString("ALREADY", tft.width() / 2, (tft.height() / 2) - 80);
    tft.drawString("RUNNING", tft.width() / 2, (tft.height() / 2) - 40);
    tft.drawString("LATEST", tft.width() / 2, (tft.height() / 2));
}
#pragma endregion

#pragma region Boot-loop guard

// Nexus 51747f1a (found during b6e31c9b/b9e2f27's Codex P2 review): this
// used to be RTC_DATA_ATTR, which the ESP-IDF bootloader reloads from the
// firmware image's zero-initializer on every reset that isn't a deep-sleep
// wake - panic, task watchdog, interrupt watchdog, and plain WDT included,
// not just a real power cycle. Those four are exactly the reset reasons
// this streak exists to count, so the old code could never actually reach
// kOtaMaxSoftResetStreak from that failure mode: each one of those resets
// wiped s_otaSoftResetStreak back to 0 before otaBootLoopGuardTripped()
// ran again. It only ever worked for a loop of clean ESP.restart() calls
// (ESP_RST_SW), which also reloads RTC_DATA_ATTR but gets re-incremented by
// the same call site before the reload matters here.
//
// RTC_NOINIT_ATTR is the attribute that genuinely isn't touched by any of
// those reset types - nothing re-initializes it except a true power-on/
// brownout, and even then it's leftover garbage rather than zeroed, which
// is what s_otaRtcMagic is for: resetRtcStateIfColdBoot() uses it to tell
// "freshly power-cycled, this garbage means nothing" apart from "mid-
// session, this is a real streak" before otaBootLoopGuardTripped() reads
// or writes s_otaSoftResetStreak. Same pattern as src/Hardware/ResetLog.cpp
// (Nexus b6e31c9b/b9e2f27).
constexpr uint32_t kOtaRtcMagic = 0x51747F1Au; // this ticket's id - memorable in a debugger dump
RTC_NOINIT_ATTR static uint32_t s_otaRtcMagic;
RTC_NOINIT_ATTR static uint8_t s_otaSoftResetStreak;
static const uint8_t kOtaMaxSoftResetStreak = 3;

// Must run before s_otaSoftResetStreak is read OR written this boot - see
// the kOtaRtcMagic comment above. Only otaBootLoopGuardTripped() calls
// this, once, first thing.
static void otaResetRtcStateIfColdBoot() {
    if (s_otaRtcMagic == kOtaRtcMagic) return;
    s_otaRtcMagic = kOtaRtcMagic;
    s_otaSoftResetStreak = 0;
}

// Returns true once 3+ consecutive software/panic/watchdog resets have
// happened without an intervening power cycle - i.e. something at boot
// (this OTA check, most likely) is in a restart loop. Called once per boot;
// safe to call more than once since only the reasons below increment the
// streak.
//
// Nexus 6c780ce2: this used to only count ESP_RST_SW, which is what a clean
// ESP.restart() reports. The real-world failure mode that slipped past this
// guard entirely was the task watchdog firing mid-OTA-download (fixed
// separately by feeding it in otaDownloadVerifyAndFlash()'s loop) -
// esp_task_wdt panics report ESP_RST_TASK_WDT, not ESP_RST_SW, so the guard
// never tripped and the badge just kept retrying the same doomed download
// every boot. A heap-exhaustion crash during OTA would show up as
// ESP_RST_PANIC the same way. Treat all three as "this boot ended itself
// abnormally" for the purposes of the streak, not just the clean-restart case.
static bool otaBootLoopGuardTripped() {
    otaResetRtcStateIfColdBoot();
    esp_reset_reason_t reason = esp_reset_reason();
    if (reason == ESP_RST_SW || reason == ESP_RST_PANIC ||
        reason == ESP_RST_TASK_WDT || reason == ESP_RST_INT_WDT ||
        reason == ESP_RST_WDT) {
        if (s_otaSoftResetStreak < 255) s_otaSoftResetStreak++;
    } else {
        s_otaSoftResetStreak = 0;
    }
    return s_otaSoftResetStreak > kOtaMaxSoftResetStreak;
}

#pragma endregion

#pragma region OTA Code

String otaUrlFor(const char* leaf) {
    return String(OTA_SERVER_URL) + BADGE_CODE_NAME + "/" + leaf;
}

String otaVersionIntToString(int packed) {
    if (packed <= 0) return String("0.0.0");
    return String(packed / 100) + "." + String((packed / 10) % 10) + "." + String(packed % 10);
}

#pragma region Dev channel targeting

// Nexus ee185607: lets a dev build reach ONE bench badge without ever being
// offered to the rest of the QA-N16R2 fleet. S3 serves static objects and
// can't filter a GET by caller identity, so the allow-list check has to
// happen here, device-side, before any URL is built - a badge that isn't on
// this list never requests anything under dev/ at all, it just keeps
// calling otaUrlFor() exactly like it always has.
static const char* const kOtaDevChannelMacs[] = {
    "F8:5B:1B:BA:50:10", // Kevin's CC15 bench badge
};

static String otaOwnMacAddress() {
    uint8_t mac[6];
    esp_read_mac(mac, ESP_MAC_WIFI_STA);
    char buf[18];
    snprintf(buf, sizeof(buf), "%02X:%02X:%02X:%02X:%02X:%02X",
             mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
    return String(buf);
}

bool otaThisDeviceIsOnDevChannel() {
    String mac = otaOwnMacAddress();
    for (const char* allowed : kOtaDevChannelMacs) {
        if (mac.equalsIgnoreCase(allowed)) return true;
    }
    return false;
}

// Dev-channel badges read a MAC-scoped prefix under the same BADGE_CODE_NAME
// namespace (no colons - these end up in an S3 key and a URL path); every
// other badge resolves to exactly the otaUrlFor() path it always has.
String otaUrlForChannel(const char* leaf) {
    if (!otaThisDeviceIsOnDevChannel()) {
        return otaUrlFor(leaf);
    }
    String macNoColons = otaOwnMacAddress();
    macNoColons.replace(":", "");
    return String(OTA_SERVER_URL) + BADGE_CODE_NAME + "/dev/" + macNoColons + "/" + leaf;
}

#pragma endregion

int OTA::getAvailableVersion() {
    ResetLog::ActionScope resetLogScope("ota:check-version"); // Nexus b6e31c9b
    // WiFiClientSecure must outlive the HTTPClient that wraps it - locals are
    // destroyed in reverse declaration order, and HTTPClient's destructor
    // calls _client->stop() on it. Declaring HTTPClient first would destroy
    // this client out from under it (Nexus 4ad13f5e QA fail).
    // Explicit WiFiClientSecure rather than letting HTTPClient::begin(String)
    // pick a TLS behavior for the https:// scheme on its own (Nexus 4ad13f5e
    // secondary note). setInsecure() is deliberate, same call as
    // BadgeRegistration.cpp's check-in: this badge ships without a CA bundle,
    // and the manifest is a public, non-secret version number - the thing
    // that actually needs integrity (the firmware image) gets its own
    // cryptographic signature check in otaDownloadVerifyAndFlash() below.
    WiFiClientSecure client;
    client.setInsecure();
    client.setHandshakeTimeout(kTlsHandshakeTimeoutS);
    HTTPClient httpClient; // Declare and initialize the HTTPClient object

    String url = otaUrlForChannel(OTA_MANIFEST_NAME);

    // BOUND THIS CALL. It had no timeout of any kind, and it runs during boot -
    // so a badge on weak WiFi (Kevin's second prototype, 2026-08-01: BenNet at
    // -69..-81 dBm versus -51 on the working one) associates, stalls in the TLS
    // round-trip to S3, and never returns from setup(). loop() never starts, the
    // menu is never rendered, and the badge looks bricked at "Boot Complete."
    // A conference hall full of marginal signal would do this at scale.
    httpClient.setConnectTimeout(4000);
    httpClient.setTimeout(4000);
    httpClient.begin(client, url);
    int httpCode = httpClient.GET();

    if (httpCode == 200) {
        String newFWVersion = httpClient.getString();
        httpClient.end(); // Close the connection
        return newFWVersion.toInt();
    }

    httpClient.end(); // Close the connection in case of failure
    return -1; // Return -1 if the version cannot be retrieved
}

// Helper: Compare semantic version strings ("1.1.1" vs "1.1.0")
bool isVersionNewer(const String& online, const String& local) {
    int onlineMajor = 0, onlineMinor = 0, onlinePatch = 0;
    int localMajor = 0, localMinor = 0, localPatch = 0;
    sscanf(online.c_str(), "%d.%d.%d", &onlineMajor, &onlineMinor, &onlinePatch);
    sscanf(local.c_str(), "%d.%d.%d", &localMajor, &localMinor, &localPatch);
    if (onlineMajor > localMajor) return true;
    if (onlineMajor < localMajor) return false;
    if (onlineMinor > localMinor) return true;
    if (onlineMinor < localMinor) return false;
    if (onlinePatch > localPatch) return true;
    return false;
}

#pragma region Signature verification

// Detached signature buffer. ECDSA P-256 DER signatures top out around 72
// bytes; 128 is headroom, not a format assumption. A sig file bigger than
// this is rejected outright rather than silently truncated.
static const size_t kOtaSigBufCap = 128;

// Downloads OTA_SIG_NAME (small - this is just the signature, not the
// image) into sigBuf. Returns true and sets sigLenOut on success.
static bool otaDownloadSignature(const String& sigUrl, uint8_t* sigBuf, size_t sigBufCap, size_t& sigLenOut) {
    WiFiClientSecure client;
    client.setInsecure();
    client.setHandshakeTimeout(kTlsHandshakeTimeoutS); // see getAvailableVersion()'s comment - TLS isn't the integrity mechanism here, the signature is.
    HTTPClient http;
    http.setConnectTimeout(4000);
    http.setTimeout(8000);
    http.begin(client, sigUrl);
    int httpCode = http.GET();
    if (httpCode != 200) {
        Serial.printf("[OTA] Signature fetch failed (HTTP %d): %s\n", httpCode, sigUrl.c_str());
        http.end();
        return false;
    }
    int len = http.getSize();
    if (len <= 0 || (size_t)len > sigBufCap) {
        Serial.printf("[OTA] Signature size implausible (%d bytes) - refusing to trust it.\n", len);
        http.end();
        return false;
    }
    WiFiClient* stream = http.getStreamPtr();
    size_t got = stream->readBytes(sigBuf, (size_t)len);
    http.end();
    if (got != (size_t)len) {
        Serial.printf("[OTA] Signature download incomplete (%u/%d bytes).\n", (unsigned)got, len);
        return false;
    }
    sigLenOut = got;
    return true;
}

// Verifies an ECDSA-P256/SHA-256 signature over hash32 against the public
// key embedded in QA/ota_pubkey.h. This is the one gate between "bytes
// fetched from S3" and "bytes this badge will boot" (Nexus 4ad13f5e /
// Mudge review 2bbb7780) - no secure boot, no flash encryption, this check
// IS the integrity/authenticity boundary.
static bool otaVerifySignature(const uint8_t hash32[32], const uint8_t* sig, size_t sigLen) {
    mbedtls_pk_context pk;
    mbedtls_pk_init(&pk);

    int rc = mbedtls_pk_parse_public_key(&pk, OTA_SIGNING_PUBLIC_KEY_DER, OTA_SIGNING_PUBLIC_KEY_DER_LEN);
    if (rc != 0) {
        Serial.printf("[OTA] Embedded OTA public key failed to parse (mbedtls %d) - refusing to flash anything.\n", rc);
        mbedtls_pk_free(&pk);
        return false;
    }

    rc = mbedtls_pk_verify(&pk, MBEDTLS_MD_SHA256, hash32, 32, sig, sigLen);
    mbedtls_pk_free(&pk);
    if (rc != 0) {
        Serial.printf("[OTA] Signature verification FAILED (mbedtls %d) - image is not trusted, not flashing.\n", rc);
        return false;
    }
    return true;
}

#pragma endregion

#pragma region Anti-rollback: embedded build version marker

// Nexus bdd810e2 (found during the 4ad13f5e hardware tamper proof): the
// signature check above proves the downloaded bytes really came from our
// signing key and weren't tampered with - it says nothing about WHICH
// version those bytes are. The manifest's version number is unsigned and
// fetched over a connection that doesn't validate TLS (getAvailableVersion()'s
// comment explains why that's considered acceptable: the manifest is public
// and non-secret). That combination lets a DNS/MITM attacker claim
// manifest=999 and hand back any OLDER, still-genuinely-signed
// image+signature pair ever published - the signature verifies clean because
// the bytes really are genuine, just not new. Worst case: downgrade to a line
// that can't OTA at all (Nexus 608d1576), stranding the device until a USB
// reflash.
//
// Fix: every build embeds its own BADGE_VERSION as a fixed-size byte
// sequence, bracketed by a magic prefix, directly in .rodata. The streaming
// download loop below - which already walks every byte of the image once to
// feed the SHA-256 - also feeds those same bytes to a scanner that looks for
// this marker. otaDownloadVerifyAndFlash() refuses to call Update.end()
// unless a marker was found AND its version is strictly newer than
// BADGE_VERSION, using the same isVersionNewer() the manifest check already
// trusts. The marker lives inside the signed bytes (the signature covers the
// whole image), so a MITM replaying an old genuine image can't edit it
// without also invalidating the signature - and an image published before
// this fix existed has no marker at all, which this treats as "not verified
// newer" and refuses, closing the downgrade path to every pre-fix release
// too.
//
// This does NOT try to use esp_app_desc_t (the struct ESP-IDF normally
// embeds for exactly this purpose, at a fixed offset near the start of the
// image). Checked directly against a locally built firmware.bin: on this
// arduino-esp32/PlatformIO toolchain that struct is baked into the
// precompiled core library ("arduino-lib-builder" / "esp-idf: v4.4.5 ..."),
// identical byte-for-byte across every build regardless of BADGE_VERSION -
// it is not actually under this project's control, so it can't carry a real
// per-build version here.
//
// Ported from QACode_27 (Nexus 10f4e073) — the live desk console runs a
// QACode_27 build precisely because this marker existed there and not here;
// without it this repo's `main` can never be the OTA source its own CI
// claims to verify, since a boot-safe anti-rollback check is the one thing
// standing between "signed" and "safe to activate."
namespace {

struct OtaEmbeddedVersionMarker {
    char magic[16];
    char version[16];
};

static_assert(sizeof(BADGE_VERSION) <= sizeof(OtaEmbeddedVersionMarker::version),
              "BADGE_VERSION too long for the embedded OTA anti-rollback marker");

// __attribute__((used)) only stops the COMPILER from treating this as dead
// code; it does not stop the LINKER's --gc-sections from dropping an
// otherwise-unreferenced data section. What actually keeps it in the final
// image is OtaVersionMarkerScanner::feed() below reading
// g_otaVersionMarker.magic as its needle - a real reference from code that's
// unconditionally linked (otaDownloadVerifyAndFlash() is on every OTA path).
__attribute__((used))
const OtaEmbeddedVersionMarker g_otaVersionMarker = {
    "BPOTA-VERS-MARK",
    BADGE_VERSION,
};

constexpr size_t kOtaMarkerLen = sizeof(OtaEmbeddedVersionMarker); // 32, fixed - no terminator scanning needed

// Streaming search for the kOtaMarkerLen-byte marker across arbitrary chunk
// boundaries, fed the same bytes (in the same chunks) otaDownloadVerifyAndFlash()
// is already hashing. Carrying forward the tail of the full scan window (not
// just the tail of the latest chunk - a chunk can be smaller than the marker
// itself) after every feed() guarantees a marker split across any number of
// chunks is still fully contained in some future (carry + chunk) window.
class OtaVersionMarkerScanner {
public:
    void feed(const uint8_t* data, size_t len) {
        if (found_) return; // one genuine marker per genuinely-built image - first match is the real one

        // static: keep this off the task stack, same reasoning as
        // otaDownloadVerifyAndFlash()'s own `buf`. Sized for that function's
        // chunk size (sizeof(buf) there is 4096) plus carry headroom - the
        // one caller of this scanner.
        static uint8_t window[(kOtaMarkerLen - 1) + 4096];
        if (carryLen_ + len > sizeof(window)) {
            // Defensive only - the real caller never feeds a chunk this large.
            len = sizeof(window) - carryLen_;
        }
        size_t windowLen = carryLen_;
        memcpy(window, carry_, carryLen_);
        memcpy(window + windowLen, data, len);
        windowLen += len;

        for (size_t i = 0; i + kOtaMarkerLen <= windowLen; i++) {
            if (memcmp(window + i, g_otaVersionMarker.magic, sizeof(g_otaVersionMarker.magic)) == 0) {
                const char* versionBytes = reinterpret_cast<const char*>(window + i + sizeof(g_otaVersionMarker.magic));
                size_t versionLen = 0;
                while (versionLen < sizeof(g_otaVersionMarker.version) && versionBytes[versionLen] != '\0') {
                    versionLen++;
                }
                version_ = String(versionBytes).substring(0, versionLen);
                found_ = true;
                return;
            }
        }

        size_t tail = windowLen < sizeof(carry_) ? windowLen : sizeof(carry_);
        memcpy(carry_, window + (windowLen - tail), tail);
        carryLen_ = tail;
    }

    bool found() const { return found_; }
    const String& version() const { return version_; }

private:
    uint8_t carry_[kOtaMarkerLen - 1] = {};
    size_t carryLen_ = 0;
    bool found_ = false;
    String version_;
};

} // namespace

#pragma endregion

// Replaces the old ESPhttpUpdate.update(binUrl) one-liner. That call left
// no hook to check anything before Update.end() activated the new boot
// partition - this version streams the image through our own SHA-256 while
// also feeding it to Update.write(), then only calls Update.end() (the
// call that actually flips esp_ota_set_boot_partition()) if the signature
// over that hash verifies. A failed/missing/forged signature calls
// Update.abort() instead, so the current, already-running partition stays
// the boot target - this looks identical to a download failure from the
// caller's side on purpose, that is the same fallback path.
static t_httpUpdate_return otaDownloadVerifyAndFlash(const String& binUrl, const String& sigUrl) {
    uint8_t sig[kOtaSigBufCap];
    size_t sigLen = 0;
    if (!otaDownloadSignature(sigUrl, sig, sizeof(sig), sigLen)) {
        return HTTP_UPDATE_FAILED;
    }

    WiFiClientSecure client;
    client.setInsecure();
    client.setHandshakeTimeout(kTlsHandshakeTimeoutS); // see getAvailableVersion()'s comment
    HTTPClient http;
    http.setConnectTimeout(4000);
    http.setTimeout(15000); // per-chunk read timeout while streaming the image
    http.begin(client, binUrl);
    int httpCode = http.GET();
    if (httpCode != 200) {
        Serial.printf("[OTA] Firmware download failed (HTTP %d): %s\n", httpCode, binUrl.c_str());
        http.end();
        return HTTP_UPDATE_FAILED;
    }

    int contentLength = http.getSize();
    if (contentLength <= 0) {
        Serial.println("[OTA] Firmware download has no usable Content-Length - aborting.");
        http.end();
        return HTTP_UPDATE_FAILED;
    }

    if (!Update.begin((size_t)contentLength)) {
        Serial.printf("[OTA] Update.begin() failed: %s\n", Update.errorString());
        http.end();
        return HTTP_UPDATE_FAILED;
    }

    mbedtls_sha256_context sha;
    mbedtls_sha256_init(&sha);
    mbedtls_sha256_starts(&sha, 0 /* SHA-256, not SHA-224 */);

    // Nexus bdd810e2: fed the exact same chunks as the SHA-256 above, so the
    // anti-rollback check below has an answer by the time the loop ends -
    // see this scanner's own comment for why it exists.
    OtaVersionMarkerScanner versionScanner;

    static uint8_t buf[4096]; // static: keep this off the task stack
    WiFiClient* stream = http.getStreamPtr();
    size_t written = 0;
    const uint32_t kStallTimeoutMs = 20000;
    uint32_t lastDataMs = millis();
    bool streamFailed = false;

    while (written < (size_t)contentLength) {
        // Nexus 6c780ce2: this loop runs on the setup()/loop() task, the
        // same one NetWatchdog::begin() armed a 20s hardware task watchdog
        // on (Nexus 453b2f9b). A 1.7MB image takes well over 20s to
        // download+flash over Wi-Fi, and nothing in here used to feed that
        // watchdog - every real OTA panic-rebooted partway through (observed
        // at ~42%, ~730KB in), and checkOTABootSafe() retried the same
        // doomed download again next boot, forever. Reset it every
        // iteration; the stream-stall guard below (kStallTimeoutMs) is the
        // thing actually responsible for noticing a truly wedged download.
        esp_task_wdt_reset();
        size_t want = (size_t)contentLength - written;
        if (want > sizeof(buf)) want = sizeof(buf);
        size_t n = stream->readBytes(buf, want);
        if (n == 0) {
            if (!http.connected() || (millis() - lastDataMs) > kStallTimeoutMs) {
                Serial.println("[OTA] Firmware download stalled - aborting.");
                streamFailed = true;
                break;
            }
            continue;
        }
        lastDataMs = millis();
        mbedtls_sha256_update(&sha, buf, n);
        versionScanner.feed(buf, n);
        if (Update.write(buf, n) != n) {
            Serial.printf("[OTA] Flash write failed: %s\n", Update.errorString());
            streamFailed = true;
            break;
        }
        written += n;
    }
    http.end();

    uint8_t hash[32];
    mbedtls_sha256_finish(&sha, hash);
    mbedtls_sha256_free(&sha);

    if (streamFailed || written != (size_t)contentLength) {
        Update.abort();
        return HTTP_UPDATE_FAILED;
    }

    if (!otaVerifySignature(hash, sig, sigLen)) {
        // Do NOT call Update.end() - that is the call that would activate
        // this partition. abort() leaves the currently-running firmware as
        // the boot target, exactly like any other failed download.
        Update.abort();
        return HTTP_UPDATE_FAILED;
    }

    // Nexus bdd810e2: a genuine signature only proves these bytes came from
    // our signing key once, at whatever version they actually are - it does
    // not prove the attacker's unsigned, unauthenticated manifest claim
    // about which version that is. Refuse to activate unless the image
    // itself (not the manifest) says it's actually newer than what's running
    // now. No marker found (an image published before this fix existed, or
    // ever) is treated the same as "not newer" - see the marker's own
    // comment for why that's the correct default, not just a cautious one.
    String embeddedVersion = versionScanner.found() ? versionScanner.version() : String("<no marker>");
    if (!versionScanner.found() || !isVersionNewer(versionScanner.version(), String(BADGE_VERSION))) {
        Serial.printf("[OTA] Anti-rollback: downloaded image reports version %s (currently running %s) - refusing to activate.\n",
                      embeddedVersion.c_str(), BADGE_VERSION);
        Update.abort();
        return HTTP_UPDATE_FAILED;
    }

    if (!Update.end(true)) {
        Serial.printf("[OTA] Update.end() failed after a verified image: %s\n", Update.errorString());
        return HTTP_UPDATE_FAILED;
    }

    return HTTP_UPDATE_OK;
}

#pragma endregion

// Manifest-only check (Nexus ad98fbf6) - factors the GET+decode+compare
// steps every other function in this file duplicates inline into one
// shared helper, for the desk console's periodic/manual "is there
// something newer" question that (unlike checkOTASync()/checkOTABootSafe())
// must NOT draw anything or restart on its own; the caller decides what to
// do with the answer. Same 4s connect/read timeouts as every other
// manifest fetch here - see getAvailableVersion()'s comment for why that
// bound exists at all.
String OTA::checkForNewerVersion() {
    HTTPClient httpClient;
    String manifestUrl = otaUrlForChannel(OTA_MANIFEST_NAME);
    httpClient.setConnectTimeout(4000);
    httpClient.setTimeout(4000);
    httpClient.begin(manifestUrl);
    int httpCode = httpClient.GET();

    if (httpCode != 200) {
        httpClient.end();
        return String("");
    }

    String manifestRaw = httpClient.getString();
    httpClient.end();
    manifestRaw.trim();
    String newFWVersion = otaVersionIntToString(manifestRaw.toInt());
    if (isVersionNewer(newFWVersion, BADGE_VERSION)) {
        return newFWVersion;
    }
    return String("");
}

// Desk-console tap-to-update path (Nexus ad98fbf6): same download/flash/
// progress-bar behavior checkOTASync() already has for a confirmed newer
// version, but a different failure ending. checkOTASync() (QA menu, a
// human watching a bench unit) hangs forever on a failed download so an
// operator notices and power-cycles it; the desk console has no operator
// standing over it, so a failed install here just logs, shows the error
// screen briefly, and returns - nothing was ever committed (Update.end()
// never ran on this path), so the badge is still on its current,
// still-good firmware and the caller can hand control back to LVGL (see
// CardApp's updateRowClickedHandler, which invalidates the screen right
// after calling this). A successful install still restarts
// unconditionally, same as every other OTA path in this file.
// std::atomic, not a plain volatile bool - OtaWorker's unattended install
// runs on core 0 while a tap or /ota-update's installUpdate() call can come
// from core 1's loop(). A plain bool's check-then-set is two separate steps;
// both cores can read it false before either writes true, letting both
// proceed into otaDownloadVerifyAndFlash() and race the shared Update
// object and this file's static download/scanner buffers (Codex P1 on
// Nexus 10f4e073's night-auto-install port, flagged on the QACode_27-mirror
// code before this ever shipped there either). compare_exchange_strong is
// the atomic test-and-set this needs: exactly one caller's CAS succeeds and
// claims the guard, no matter which core gets there first.
static std::atomic<bool> otaInstallInProgress{false};

bool OTA::installInProgress() { return otaInstallInProgress.load(); }

void OTA::installUpdate(const String& toVersion) {
    bool expected = false;
    if (!otaInstallInProgress.compare_exchange_strong(expected, true)) {
        Serial.println("[OTA] installUpdate() already running via another path - ignoring concurrent call");
        return;
    }
    indicate_updating(BADGE_VERSION, toVersion.c_str());

    Serial.println("[OTA] Update is downloading/installing...");
    Serial.println("[OTA] Do not power off the badge");
    String binUrl = otaUrlForChannel(OTA_BINARY_NAME);
    String sigUrl = otaUrlForChannel(OTA_SIG_NAME);
    Serial.print("[OTA] Downloading: ");
    Serial.println(binUrl);

    Update.onProgress([](size_t done, size_t total) {
        if (total) OTA::indicate_progress((int)((done * 100) / total));
    });

    // Same signed verify-and-flash path checkOTASync()/checkOTABootSafe() use
    // (Nexus 4ad13f5e) - this tap-to-update path doesn't get a pass on
    // signature checking just because a human initiated it.
    t_httpUpdate_return ret = otaDownloadVerifyAndFlash(binUrl, sigUrl);
    switch (ret) {
    case HTTP_UPDATE_OK:
        Serial.println("[OTA] Your badge is updated!");
        rememberJustFlashed(toVersion);
        indicate_restarting();
        ResetLog::record("ota-install-ok");
        ESP.restart();
        break;

    case HTTP_UPDATE_FAILED:
    default:
        Serial.println("[OTA] Download/verify/install failed - see [OTA] log lines above - staying on current firmware.");
        indicate_error_download();
        delay(2000);
        break;
    }
    // Only reached on failure - the success case restarts above and never
    // gets here.
    otaInstallInProgress = false;
}

void OTA::checkOTASync()
{
    int wifi_creds;
    tft.fillScreen(TFT_BLACK);
    tft.setTextColor(TFT_WHITE);
    tft.setTextSize(3);

    // Since this is a task, we don't get to use the memory of the OTA class.
    // WiFiClientSecure declared before HTTPClient so it outlives it - see
    // getAvailableVersion()'s destruction-order comment (Nexus 4ad13f5e QA fail).
    // The manifest is public/non-secret; the firmware image gets its own
    // signature check below.
    WiFiClientSecure manifestClient;
    manifestClient.setInsecure();
    manifestClient.setHandshakeTimeout(kTlsHandshakeTimeoutS);
    HTTPClient httpClient;

    // Start
    indicate_start();

    // Check update server
    // Try to download the manifest(pull file version, containing an int)
    String manifestUrl = otaUrlForChannel(OTA_MANIFEST_NAME);
    httpClient.setConnectTimeout(4000);
    httpClient.setTimeout(4000);
    httpClient.begin(manifestClient, manifestUrl);
    int httpCode = httpClient.GET();

    if (httpCode == 200)
    {
        // I - Manifest downloaded
        indicate_manifest_load();

        // The manifest holds a PACKED INTEGER (111), not a dotted string.
        // Comparing it directly against BADGE_VERSION made sscanf read "110" as
        // major version 110, so every manifest looked newer than every badge and
        // this path offered an update unconditionally - which, combined with the
        // shared root URL, meant pressing Update installed another firmware
        // line's image. Decode first, then compare like for like.
        String manifestRaw = httpClient.getString();
        manifestRaw.trim();
        String newFWVersion = otaVersionIntToString(manifestRaw.toInt());
        Serial.print("[OTA] Current firmware version: ");
        Serial.println(BADGE_VERSION);
        Serial.print("[OTA] Available firmware version: ");
        Serial.print(newFWVersion);
        Serial.print(" (manifest raw: ");
        Serial.print(manifestRaw);
        Serial.println(")");

        if (isVersionNewer(newFWVersion, BADGE_VERSION))
        {
            // D - Downloading update
            indicate_updating(BADGE_VERSION, newFWVersion.c_str());

            Serial.println("[OTA] Update is downloading/installing...");
            Serial.println("[OTA] Do not power off the badge");
            String binUrl = otaUrlForChannel(OTA_BINARY_NAME);
            String sigUrl = otaUrlForChannel(OTA_SIG_NAME);
            Serial.print("[OTA] Downloading: ");
            Serial.println(binUrl);

            // Without this the badge shows a static "do not power off" screen for
            // ~30 seconds with no sign of life, which is indistinguishable from a
            // hang - and the one screen where a user must NOT reach for the power.
            Update.onProgress([](size_t done, size_t total) {
                if (total) OTA::indicate_progress((int)((done * 100) / total));
            });

            // Nexus 4ad13f5e: this used to be ESPhttpUpdate.update(binUrl), which
            // flashes whatever it downloads with zero verification. Now downloads,
            // hashes, and only flips the boot partition if the image's signature
            // checks out against QA/ota_pubkey.h - see otaDownloadVerifyAndFlash().
            t_httpUpdate_return ret = otaDownloadVerifyAndFlash(binUrl, sigUrl);

            // I don't think this code actually is triggered unless HTTP fails.
            switch (ret)
            {
            case HTTP_UPDATE_FAILED:
                Serial.println("[OTA] Download/verify failed - see [OTA] log lines above for which stage.");

                indicate_error_download();
                for (;;)
                {
                    delay(200);
                }
                break;

            case HTTP_UPDATE_NO_UPDATES:
                Serial.println("[OTA] Your badge is running the latest firmware");
                // Latest version
                indicate_error_latest_version();
                delay(10000);
                ResetLog::record("ota-sync-already-latest");
                ESP.restart();
                break;

            case HTTP_UPDATE_OK:
                Serial.println("[OTA] Your badge is updated!");
                rememberJustFlashed(newFWVersion);
                indicate_restarting();
                ResetLog::record("ota-sync-install-ok");
                ESP.restart();
                break;
            }
        }
        else
        {
            // Latest version
            indicate_error_latest_version();
            delay(10000);
            ResetLog::record("ota-sync-not-newer");
            ESP.restart();
        }
        WiFi.disconnect();
    }
    else
    {
#ifdef DEBUG
        Serial.println("HTTP didn't throw a 200 :(");
        Serial.println(urlbuf);
        Serial.println(httpCode);
        WiFi.disconnect();
#endif

        Serial.println("[OTA] Download server error. Please try again later.");
        indicate_error_download();
        delay(10000);
        ResetLog::record("ota-sync-manifest-fetch-failed");
        ESP.restart();
    }
}

// See the declaration in ota.hpp for why this exists as a separate function
// rather than a flag on checkOTASync(). No full-screen countdown theatrics
// here either - those are fine for a menu item a human just pressed, not for
// every single boot of a product that mostly isn't updating.
void OTA::checkOTABootSafe()
{
    if (otaBootLoopGuardTripped()) {
        Serial.printf("[OTA] Boot-loop guard tripped (%u consecutive software resets) - skipping OTA check this boot.\n",
                      (unsigned)s_otaSoftResetStreak);
        return;
    }

    // WiFiClientSecure declared before HTTPClient so it outlives it - see
    // getAvailableVersion()'s destruction-order comment (Nexus 4ad13f5e QA fail).
    WiFiClientSecure manifestClient;
    manifestClient.setInsecure();
    manifestClient.setHandshakeTimeout(kTlsHandshakeTimeoutS);
    HTTPClient httpClient;
    String manifestUrl = otaUrlForChannel(OTA_MANIFEST_NAME);
    httpClient.setConnectTimeout(4000);
    httpClient.setTimeout(4000);
    httpClient.begin(manifestClient, manifestUrl);
    esp_task_wdt_reset(); // full 20 s for DNS + connect + (bounded) handshake + read
    int httpCode = httpClient.GET();
    esp_task_wdt_reset();

    if (httpCode != 200) {
        // DNS hiccup, timeout, 4xx/5xx, or (as of this writing) simply no
        // DESK-N16R2 manifest published yet - none of that is grounds to
        // block or restart. Log and let setup() continue into the app.
        Serial.printf("[OTA] Boot check failed (HTTP %d) - continuing boot without update.\n", httpCode);
        httpClient.end();
        return;
    }

    String manifestRaw = httpClient.getString();
    httpClient.end();
    manifestRaw.trim();
    String newFWVersion = otaVersionIntToString(manifestRaw.toInt());
    Serial.print("[OTA] Current firmware version: ");
    Serial.println(BADGE_VERSION);
    Serial.print("[OTA] Available firmware version: ");
    Serial.print(newFWVersion);
    Serial.print(" (manifest raw: ");
    Serial.print(manifestRaw);
    Serial.println(")");

    if (!isVersionNewer(newFWVersion, BADGE_VERSION)) {
        Serial.println("[OTA] Already running latest firmware - continuing boot.");
        return;
    }

    Serial.println("[OTA] Update available - downloading/installing...");
    Serial.println("[OTA] Do not power off the badge");
    String binUrl = otaUrlForChannel(OTA_BINARY_NAME);
    String sigUrl = otaUrlForChannel(OTA_SIG_NAME);
    indicate_updating(BADGE_VERSION, newFWVersion.c_str());
    Update.onProgress([](size_t done, size_t total) {
        if (total) OTA::indicate_progress((int)((done * 100) / total));
    });

    // Nexus 4ad13f5e: see checkOTASync()'s comment on the same call - this
    // boot-time path trusted ESPhttpUpdate.update() just as unconditionally.
    t_httpUpdate_return ret = otaDownloadVerifyAndFlash(binUrl, sigUrl);
    switch (ret)
    {
    case HTTP_UPDATE_OK:
        // The only outcome here that still restarts: a new image was
        // actually flashed, so running it requires a reboot. That new image
        // boots into this same function, sees itself as latest, and does
        // not restart again.
        Serial.println("[OTA] Update installed - restarting into it.");
        rememberJustFlashed(newFWVersion);
        indicate_restarting();
        ResetLog::record("ota-bootsafe-install-ok");
        ESP.restart();
        break;

    case HTTP_UPDATE_NO_UPDATES:
        Serial.println("[OTA] Server reports no update after all - continuing boot.");
        break;

    case HTTP_UPDATE_FAILED:
    default:
        Serial.println("[OTA] Download/verify/install failed - see [OTA] log lines above - continuing boot on current firmware.");
        break;
    }
}

#pragma endregion