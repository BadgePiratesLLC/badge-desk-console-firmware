#pragma once

#include "Includes.h"
#include <HTTPClient.h>
#include <ESP32httpUpdate.h>
#include <TFT_eSPI.h>  // TFT library

#define OTA_SERVER_URL "https://bpotaupdates.s3.us-east-1.amazonaws.com/"
#define OTA_MANIFEST_NAME "version"
#define OTA_BINARY_NAME "firmware.bin" // Don't make this firmware-version-X.bin, this shouldn't need to be changed.
// Detached signature for OTA_BINARY_NAME (Nexus 4ad13f5e) - same prefix,
// produced by tools/sign_firmware.py at release time. ota.cpp refuses to
// let a downloaded image boot unless this verifies against the embedded
// public key in QA/ota_pubkey.h.
#define OTA_SIG_NAME "firmware.bin.sig"
#include "Hardware/BadgeVersion.h"

// Every badge firmware line used to publish to - and read from - the SAME two
// objects at the root of the bucket. One global firmware image for all of them.
// BasicCodeForQA and QACode_27 both hardcode the URL above, so publishing a new
// QA build to the root would have pushed QA firmware onto conference badges
// running a completely different codebase.
//
// Updates are now namespaced by BADGE_CODE_NAME, which the badge already knows
// about itself and already reports at check-in:
//     <OTA_SERVER_URL><BADGE_CODE_NAME>/version
//     <OTA_SERVER_URL><BADGE_CODE_NAME>/firmware.bin
//
// The root objects stay frozen forever. Badges already in the field have the
// root path compiled in and cannot be redirected, so the only safe thing is for
// the root to keep answering with a version they will never consider newer.
// Do not delete them either - a 404 is not a path the old client was tested on.
String otaUrlFor(const char* leaf);

// True only on badges whose own WiFi MAC is in the dev-channel allow-list
// compiled into ota.cpp (Nexus ee185607). Exposed so the UI can label a
// dev-channel badge as such - otherwise "DEV" and "production" bench units
// look identical on screen, which is exactly the mix-up a MAC allow-list
// exists to prevent.
bool otaThisDeviceIsOnDevChannel();

// Same leaf names as otaUrlFor() (version / firmware.bin / firmware.bin.sig),
// but resolves to a MAC-scoped <BADGE_CODE_NAME>/dev/<MAC>/ prefix for an
// allow-listed badge instead of the shared production path. Every function
// in this file that fetches a manifest, binary, or signature calls this
// instead of otaUrlFor() directly, so dev-channel targeting is automatic
// everywhere OTA touches the network, not something each call site has to
// remember to opt into.
String otaUrlForChannel(const char* leaf);

// Decode the manifest's packed integer (111 -> "1.1.1"). The manifest stores an
// int, but version comparison is done on dotted strings, and mixing the two is
// how checkOTASync() ended up treating "110" as major version 110 and offering
// an "update" to every badge that asked.
String otaVersionIntToString(int packed);

class OTA{
    private:
        // NOTE: no TFT instance here on purpose. There used to be a private
        // `static TFT_eSPI tft;`, which is a SECOND TFT_eSPI object with its own
        // rotation state. It never got setRotation(3), so it thought the panel
        // was 240x320 portrait while it is driven 320x240 landscape - and every
        // fillScreen() left a quarter of the screen showing whatever was behind.
        // The global `tft` from Screen_Module is already configured; use that.
        static int isWifiAvailable();

        // Progess indicators
        static void indicate_progress(int percent);
        static void indicate_start();
        static void indicate_wifi_connected();
        static void indicate_manifest_load();
        // fromVersion/toVersion are dotted strings ("2.1.8" / "2.1.9"), shown
        // on the full-screen progress display so whoever is watching knows
        // what's being installed, not just that *something* is.
        static void indicate_updating(const char* fromVersion, const char* toVersion);
        // Shown right before ESP.restart() once a flash has actually
        // succeeded - the gap between "Update.end() returns" and the reboot
        // actually happening is a few hundred ms, long enough that a blank
        // or stale screen there reads as a hang.
        static void indicate_restarting();

        // Error indicators
        static void indicate_error_wifi_unavailable();
        static void indicate_error_wifi_rejected(); // PW Fail or uncommon connection hiccup
        static void indicate_error_download();
        static void indicate_error_latest_version();

    public:
        static void checkOTASync();

        // Boot-time variant (Nexus 71d79183). checkOTASync() above is only
        // ever safe from a menu item on a running badge: every exit path
        // either restarts the device (success, no-update, already-latest)
        // or hangs forever (download failed). Called unconditionally from
        // setup(), as the desk console used to, that is a guaranteed boot
        // loop the instant the manifest is missing/unreachable - which is
        // exactly what happened on real hardware. This version only ever
        // restarts after a real, successfully-flashed update; every other
        // outcome logs and returns so boot continues. It also carries its
        // own boot-loop guard, independent of the caller.
        static void checkOTABootSafe();

        // Manifest-only check, no download/flash/restart (Nexus ad98fbf6).
        // Returns "" if the manifest is unreachable or the badge is already
        // on the latest version; otherwise the dotted available version
        // (e.g. "2.4.0"), suitable for a button label or header badge.
        // Blocking HTTP, same 4s timeout as every other manifest fetch in
        // this file - callers off the UI task (see Console/OtaWorker.h).
        static String checkForNewerVersion();

        // Downloads and flashes `toVersion`, full-screen raw-TFT takeover,
        // same progress/do-not-power-off/rollback behavior checkOTASync()
        // always had for this part - factored out so the desk console's
        // tap-to-update paths (Settings, header detail) reuse the exact
        // flash path checkOTASync() already exercises from the QA menu,
        // rather than a second, divergent copy of it. Always ends in
        // ESP.restart() - success restarts into the new image, failure
        // restarts back into the current one (nothing was committed, so
        // that's the rollback) - so control never returns to the caller.
        static void installUpdate(const String& toVersion);

        // True from the moment installUpdate() starts downloading until it
        // either restarts (success) or gives up (failure) - covers every
        // caller (on-device tap, /ota-update, OtaWorker's unattended
        // night-window install), since they all share the same Update
        // object and this file's static download/scanner buffers. A second
        // concurrent installUpdate() call is a no-op while this is true
        // (Nexus d2f116ae P1) rather than racing the first one's flashing
        // state. Also lets console_main.cpp's loop() stop driving
        // LVGL/AppManager while this raw-TFT progress screen owns the
        // display (Nexus d2f116ae P2) - a tap waking the badge mid-install
        // must not repaint over it.
        static bool installInProgress();

        void checkForUpdates();
        bool isUpdateAvailable();
        void showUpdateScreen();  // UI handling function
        int getAvailableVersion();

        // One line for the Cards idle screen's status footer: "Up to date
        // (v2.1.9)" normally, or "Updated to v2.1.9" for the first boot
        // after an OTA flash actually lands (one-shot - reading this clears
        // the flag, so it reverts to "Up to date" on the next call).
        static String otaStatusLine();
};
// Returns true if 'online' version is newer than 'local' version (semantic versioning)
bool isVersionNewer(const String& online, const String& local);