#pragma once
#include <Arduino.h>

// Buyer-doable Wi-Fi provisioning for the desk console — Nexus 71d79183 (AC4).
//
// console_main.cpp previously called connectToWiFiWithResult() (QA/WiFi_Settings.cpp),
// which only ever connects via a hardcoded SSID list or an SD card the buyer
// would have to pre-load by hand — neither is something a buyer with a boxed
// unit and a phone can do. This module replaces that call: it tries the
// last-saved network first (a couple of attempts before giving up — Nexus
// 4c522109, so one slow/flaky router reboot at the same moment as the badge's
// own boot doesn't flip it into setup mode for no reason), and if that fails
// it opens a captive portal (SoftAP + DNS wildcard + a one-field HTML form)
// that any phone will surface automatically, no serial cable and no
// compiled-in SSID required.
namespace WiFiProvisioning {

// Blocks until the device is connected to Wi-Fi in station mode. On a
// previously-provisioned unit this returns in a few seconds. On a fresh
// unit it serves the captive portal indefinitely and only returns after a
// buyer submits working credentials (the device reboots itself on save, so
// in practice this call either returns connected or never returns).
void begin();

// Nexus 4c522109: Settings > Wi-Fi > "Set up Wi-Fi again" — re-opens the
// exact same captive portal a fresh unit shows, for when the old network is
// gone for good (moved house, router replaced) rather than just renamed.
// Blocks forever the same way begin()'s fallback does — the device reboots
// itself once new credentials are submitted. Does NOT touch AuthToken's NVS
// namespace, so the pairing token (and any host already paired against it)
// survives this across the Wi-Fi change — no re-pair needed.
void reopenSetupPortal();

// Reads the currently-persisted station credentials straight out of NVS
// (the same "wifi_cfg" Preferences namespace begin() reads at boot).
// Returns false with both strings left untouched if nothing has ever been
// saved yet. Used by WiFiChangeManager to know what to roll back to.
bool savedCredentials(String& outSsid, String& outPassword);

// Overwrites the persisted station credentials. Called by
// WiFiChangeManager only after it has confirmed the new network actually
// works — never speculatively, so a badge that loses power mid-change still
// has its last-known-good network to fall back to on reboot.
void persistCredentials(const String& ssid, const String& password);

// Wipes the persisted station credentials — Nexus 4c522109 section C
// (factory reset). A badge that calls this and then reboots lands straight
// in the first-run captive portal, same as a unit fresh from the factory.
void clearPersisted();

} // namespace WiFiProvisioning
