#ifndef HARDWARE_BADGE_REGISTRATION_H
#define HARDWARE_BADGE_REGISTRATION_H

#include <Arduino.h>


// "registered", not "badge_registered". The .cpp redefined this after including
// the header, so storage has always used the short form -- and NVS keys are
// capped at 15 characters, which "badge_registered" (16) exceeds anyway.
#define NVS_KEY_REGISTERED "registered"
#define NVS_KEY_TIME "reg_time"
#define NVS_KEY_LAST_CHECKIN "last_checkin"
#define NVS_KEY_CODE_VERSION "code_version"
#define NVS_KEY_WIFI_SSID "wifi_ssid"


void handleBadgeRegistration();
int handleBadgeRegistrationWithResult();

// Build the check-in JSON. Single source of truth: the payload used to be
// hand-concatenated in two near-duplicate functions, so any added field had to
// be added twice or the two paths reported different things about one badge.
String buildCheckinPayload(const char* badge_id, const String& regTime, const String& timestamp);

// Increment and return the persistent boot counter. Call once, early in setup().
// It is the denominator for reset_reason - three PANICs means nothing until you
// know whether the badge booted three times or three hundred.
uint32_t bumpBootCount();

// Record the outcome of a QA self-test so the fleet record can answer "has this
// badge ever passed QA, and when". whenISO may be null if time is not synced.
void saveQaResult(const char* result, const char* whenISO);
bool isBadgeRegistered();
String getRegistrationTime();
String getLastCheckinTime();
String getCodeVersion();
String getWiFiSSID();
int getTimesSeen();
void incrementTimesSeen();

#endif // HARDWARE_BADGE_REGISTRATION_H
