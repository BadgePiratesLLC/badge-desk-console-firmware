#include "Hardware/BadgeVersion.h"
#include "Hardware/BadgeRegistration.h"
#include "board_config.h"
#include <nvs_flash.h>
#include <nvs.h>
#include <WiFi.h>
#include <HTTPClient.h>
#include <WiFiClientSecure.h>
#include <ArduinoJson.h>
#include <SD.h>
#include <Adafruit_MAX1704X.h>
#include <esp_system.h>
#include "QA/ntp_sync.h" // To get the time

extern Adafruit_MAX17048 max17048;
extern bool max17048_available;

// Key names live in BadgeRegistration.h. They used to be redefined here too,
// with NVS_KEY_REGISTERED disagreeing between the two -- a redefinition warning
// that was also a latent bug: anything else including the header would have
// read a different key than this file writes.
#define NVS_NAMESPACE "badge_setup"
#define NVS_KEY_CODE_NAME "code_name"

#define NVS_KEY_BOOT_COUNT "boot_count"
#define NVS_KEY_QA_RESULT  "qa_result"
#define NVS_KEY_QA_TIME    "qa_time"

// The API endpoint
const char* api_url = "https://h9espsict2.execute-api.us-east-1.amazonaws.com/register";

extern NTPManager ntpManager; // Access the global NTPManager instance from main.cpp

// ---------------------------------------------------------------------------
// Check-in telemetry
//
// The payload used to be built by string concatenation, twice, in two
// near-duplicate functions - so every added field had to be added in both
// places or the two code paths would silently report different things about the
// same badge. One builder, one serialiser, called from both.
// ---------------------------------------------------------------------------

// esp_reset_reason() is the difference between "somebody power-cycled it" and
// "it panicked". Without this, a badge crash-looping at a conference is
// invisible until an attendee walks up and mentions it.
static const char* resetReasonName() {
    switch (esp_reset_reason()) {
        case ESP_RST_POWERON:  return "POWERON";
        case ESP_RST_EXT:      return "EXT";
        case ESP_RST_SW:       return "SW";
        case ESP_RST_PANIC:    return "PANIC";
        case ESP_RST_INT_WDT:  return "INT_WDT";
        case ESP_RST_TASK_WDT: return "TASK_WDT";
        case ESP_RST_WDT:      return "WDT";
        case ESP_RST_DEEPSLEEP:return "DEEPSLEEP";
        case ESP_RST_BROWNOUT: return "BROWNOUT";
        case ESP_RST_SDIO:     return "SDIO";
        default:               return "UNKNOWN";
    }
}

// Monotonic per-badge boot counter. It is the denominator for reset_reason:
// three PANICs means nothing until you know whether it booted three times or
// three hundred.
uint32_t bumpBootCount() {
    nvs_handle_t h;
    if (nvs_open(NVS_NAMESPACE, NVS_READWRITE, &h) != ESP_OK) return 0;
    uint32_t count = 0;
    nvs_get_u32(h, NVS_KEY_BOOT_COUNT, &count);
    count++;
    nvs_set_u32(h, NVS_KEY_BOOT_COUNT, count);
    nvs_commit(h);
    nvs_close(h);
    return count;
}

static uint32_t readBootCount() {
    nvs_handle_t h;
    if (nvs_open(NVS_NAMESPACE, NVS_READONLY, &h) != ESP_OK) return 0;
    uint32_t count = 0;
    nvs_get_u32(h, NVS_KEY_BOOT_COUNT, &count);
    nvs_close(h);
    return count;
}

// Written by the QA self-test so the fleet record can answer "has this badge
// ever passed QA, and when" without anyone keeping a spreadsheet.
void saveQaResult(const char* result, const char* whenISO) {
    nvs_handle_t h;
    if (nvs_open(NVS_NAMESPACE, NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_str(h, NVS_KEY_QA_RESULT, result);
    nvs_set_str(h, NVS_KEY_QA_TIME, whenISO ? whenISO : "");
    nvs_commit(h);
    nvs_close(h);
}

static String readNvsString(const char* key) {
    nvs_handle_t h;
    if (nvs_open(NVS_NAMESPACE, NVS_READONLY, &h) != ESP_OK) return String("");
    size_t len = 0;
    if (nvs_get_str(h, key, NULL, &len) != ESP_OK) { nvs_close(h); return String(""); }
    char* buf = new char[len];
    esp_err_t err = nvs_get_str(h, key, buf, &len);
    nvs_close(h);
    String out = (err == ESP_OK) ? String(buf) : String("");
    delete[] buf;
    return out;
}

String buildCheckinPayload(const char* badge_id, const String& regTime, const String& timestamp) {
    JsonDocument doc;

    // --- identity, unchanged: the API and site already depend on these ---
    doc["badge_id"]        = badge_id;
    doc["registered_time"] = regTime;
    doc["last_checkin"]    = timestamp;
    doc["code_version"]    = BADGE_VERSION;
    doc["code_name"]       = BADGE_CODE_NAME;
    doc["wifi_ssid"]       = WiFi.SSID();

    // --- build identity: code_version alone is ambiguous during development,
    //     where 1.1.1 has meant several different binaries in a single day ---
    doc["firmware_build"]  = __DATE__ " " __TIME__;
    doc["board"]           = BOARD_NAME;

    // --- health / crash telemetry ---
    doc["reset_reason"]    = resetReasonName();
    doc["boot_count"]      = readBootCount();
    doc["uptime_ms"]       = millis();
    doc["free_heap"]       = ESP.getFreeHeap();
    doc["min_free_heap"]   = ESP.getMinFreeHeap();

    // --- power. Distinguish "no gauge" from "flat battery": a null is missing
    //     data, 0.0 would be a reading, and confusing the two would send us
    //     chasing dead batteries that were never measured ---
#if HAS_FUEL_GAUGE
    if (max17048_available) {
        doc["battery_voltage"] = max17048.cellVoltage();
        doc["battery_percent"] = max17048.cellPercent();
    } else {
        doc["battery_voltage"] = nullptr;
        doc["battery_percent"] = nullptr;
    }
#else
    doc["battery_voltage"] = nullptr;
    doc["battery_percent"] = nullptr;
#endif

    // --- hardware inventory: which revision is this actually, without opening
    //     a spreadsheet or a badge ---
    doc["chip_model"]      = ESP.getChipModel();
    doc["chip_revision"]   = ESP.getChipRevision();
    // Raw bytes, not MB. Integer division truncated the N16R2's ~2095104 usable
    // PSRAM bytes to "1MB" and would have had us chasing a hardware fault that
    // was really a rounding error. Let the site format it.
    doc["flash_size_bytes"] = ESP.getFlashChipSize();
    doc["psram_size_bytes"] = ESP.getPsramSize();
    doc["sd_present"]      = (SD.cardSize() > 0);
    doc["wifi_rssi"]       = WiFi.RSSI();

    // The dashboard has had ip_address and cpu_temp columns all along; the
    // firmware simply never sent them, so they rendered blank next to fields
    // that worked. Both are free to read.
    doc["ip_address"]      = WiFi.localIP().toString();
    doc["cpu_temp"]        = temperatureRead();   // ESP32-S3 internal sensor, degC

    // --- QA provenance ---
    String qaResult = readNvsString(NVS_KEY_QA_RESULT);
    if (qaResult.length()) {
        doc["qa_result"] = qaResult;
        doc["qa_time"]   = readNvsString(NVS_KEY_QA_TIME);
    }

    // NOTE: wifi_bssid is deliberately NOT sent. It gives coarse per-AP location
    // for whoever is wearing the badge, which is a disclosure decision for Kevin
    // and the event - not something to start collecting as a side effect of a
    // telemetry expansion.

    String out;
    serializeJson(doc, out);
    return out;
}

// ---------------------------------------------------------------------------
// HTTP check-in helpers: explicit TLS, timeouts, and one bounded retry
// ---------------------------------------------------------------------------

#define CHECKIN_CONNECT_TIMEOUT_MS  8000   // TLS handshake on a busy ESP32 can take 2-3s
// The register Lambda (BadgeDashboard/lambda/badge-register) sits on an
// Aurora Serverless v2 cluster with MinCapacity=0 / 5min auto-pause. A cold
// ExecuteStatement hits DatabaseResumingException and retries with backoff
// [1,2,4,8,8]s -- up to 23s -- before the Lambda/API Gateway integration
// times out at 30s (Nexus a6cf8959, 1ed71299). 10s here was shorter than
// that server-side retry budget, so any check-in after >=5min idle (i.e.
// almost every boot) read-timed-out on a server that was still working
// (Nexus ed93af85: HTTP -11). Match the integration ceiling plus margin.
#define CHECKIN_READ_TIMEOUT_MS    32000
#define CHECKIN_RETRY_DELAY_MS      2000   // pause between attempts
#define CHECKIN_MAX_ATTEMPTS           2   // original try + one retry

static int attemptCheckinPost(const String& jsonPayload) {
    WiFiClientSecure client;
    // setInsecure() is deliberate: this badge ships without a CA bundle.
    // The check-in payload is non-secret telemetry, so server-impersonation
    // risk is acceptable here. If that changes, pin the Amazon root CA instead.
    client.setInsecure();

    HTTPClient http;
    http.begin(client, api_url);
    http.setConnectTimeout(CHECKIN_CONNECT_TIMEOUT_MS);
    http.setTimeout(CHECKIN_READ_TIMEOUT_MS);
    http.addHeader("Content-Type", "application/json");
    int code = http.POST(jsonPayload);
    http.end();
    return code;
}

// Returns the HTTP response code on success (200/201), or the last error code.
static int doCheckinWithRetry(const String& jsonPayload) {
    int code = -1;
    for (int attempt = 1; attempt <= CHECKIN_MAX_ATTEMPTS; attempt++) {
        code = attemptCheckinPost(jsonPayload);
        if (code == 200 || code == 201) return code;
        if (code == HTTPC_ERROR_READ_TIMEOUT) {
            Serial.printf("[BR] Attempt %d/%d: connected but timed out reading response\n",
                          attempt, CHECKIN_MAX_ATTEMPTS);
        } else if (code < 0) {
            Serial.printf("[BR] Attempt %d/%d: could not connect (HTTP %d)\n",
                          attempt, CHECKIN_MAX_ATTEMPTS, code);
        } else {
            Serial.printf("[BR] Attempt %d/%d: server returned HTTP %d\n",
                          attempt, CHECKIN_MAX_ATTEMPTS, code);
        }
        if (attempt < CHECKIN_MAX_ATTEMPTS) delay(CHECKIN_RETRY_DELAY_MS);
    }
    return code;
}

void handleBadgeRegistration() {
    Serial.println("--- Badge Registration Check ---");
    
    // Check if already registered
    bool alreadyRegistered = isBadgeRegistered();
    
    // Initialize NVS
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    ESP_ERROR_CHECK(err);

    nvs_handle_t my_handle;
    err = nvs_open(NVS_NAMESPACE, NVS_READWRITE, &my_handle);
    if (err != ESP_OK) {
        Serial.printf("[BR] Error opening NVS: %s\n", esp_err_to_name(err));
        return;
    }

    // Perform registration or check-in if WiFi is connected
    if (WiFi.status() == WL_CONNECTED) {
        Serial.println("[BR] Registering or checking in badge...");

        // Get Badge ID (MAC Address)
        uint8_t mac[6];
        esp_read_mac(mac, ESP_MAC_WIFI_STA);
        char badge_id[18];
        snprintf(badge_id, sizeof(badge_id), "%02X:%02X:%02X:%02X:%02X:%02X", mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);

        // Get Timestamps and Info
        String timestamp = ntpManager.getFormattedTimeISO8601();
        String codeVersion = BADGE_VERSION;
        String codeName = BADGE_CODE_NAME;
        String wifiSSID = WiFi.SSID();
        String regTime = getRegistrationTime();
        if (regTime == "Not Found" || regTime == "Error") regTime = timestamp; // fallback for first registration

        // Construct JSON payload (add new fields)
        String jsonPayload = buildCheckinPayload(badge_id, regTime, timestamp);

        Serial.println("[BR] JSON Payload:");
        Serial.println(jsonPayload);

        int httpResponseCode = doCheckinWithRetry(jsonPayload);

        if (httpResponseCode == 200 || httpResponseCode == 201) {
            Serial.println("[BR] Registration/check-in successful. Saving to NVS.");
            nvs_set_i8(my_handle, NVS_KEY_REGISTERED, 1);
            if (!alreadyRegistered) {
                nvs_set_str(my_handle, NVS_KEY_TIME, timestamp.c_str());
            }
            nvs_set_str(my_handle, NVS_KEY_LAST_CHECKIN, timestamp.c_str());
            nvs_set_str(my_handle, NVS_KEY_CODE_VERSION, codeVersion.c_str());
            nvs_set_str(my_handle, NVS_KEY_CODE_NAME, codeName.c_str());
            nvs_set_str(my_handle, NVS_KEY_WIFI_SSID, wifiSSID.c_str());
            nvs_commit(my_handle);
        } else {
            Serial.printf("[BR] Registration/check-in failed. HTTP: %d\n", httpResponseCode);
        }
    } else {
        Serial.println("[BR] No WiFi. Will retry on next boot.");
    }

    nvs_close(my_handle);
}

bool isBadgeRegistered() {
    esp_err_t err = nvs_flash_init();
    if (err != ESP_OK) return false;

    nvs_handle_t my_handle;
    err = nvs_open(NVS_NAMESPACE, NVS_READONLY, &my_handle);
    if (err != ESP_OK) return false;

    int8_t badge_registered = 0;
    err = nvs_get_i8(my_handle, NVS_KEY_REGISTERED, &badge_registered);
    nvs_close(my_handle);

    return (err == ESP_OK && badge_registered == 1);
}


String getRegistrationTime() {
    esp_err_t err = nvs_flash_init();
    if (err != ESP_OK) return "Error";
    nvs_handle_t my_handle;
    err = nvs_open(NVS_NAMESPACE, NVS_READONLY, &my_handle);
    if (err != ESP_OK) return "Error";
    size_t required_size;
    err = nvs_get_str(my_handle, NVS_KEY_TIME, NULL, &required_size);
    if (err != ESP_OK) {
        nvs_close(my_handle);
        return "Not Found";
    }
    char* reg_time = new char[required_size];
    err = nvs_get_str(my_handle, NVS_KEY_TIME, reg_time, &required_size);
    nvs_close(my_handle);
    String timeStr = (err == ESP_OK) ? String(reg_time) : "Error";
    delete[] reg_time;
    return timeStr;
}

String getLastCheckinTime() {
    esp_err_t err = nvs_flash_init();
    if (err != ESP_OK) return "Error";
    nvs_handle_t my_handle;
    err = nvs_open(NVS_NAMESPACE, NVS_READONLY, &my_handle);
    if (err != ESP_OK) return "Error";
    size_t required_size;
    err = nvs_get_str(my_handle, NVS_KEY_LAST_CHECKIN, NULL, &required_size);
    if (err != ESP_OK) {
        nvs_close(my_handle);
        return "Not Found";
    }
    char* checkin_time = new char[required_size];
    err = nvs_get_str(my_handle, NVS_KEY_LAST_CHECKIN, checkin_time, &required_size);
    nvs_close(my_handle);
    String timeStr = (err == ESP_OK) ? String(checkin_time) : "Error";
    delete[] checkin_time;
    return timeStr;
}

String getCodeVersion() {
    esp_err_t err = nvs_flash_init();
    if (err != ESP_OK) return "Error";
    nvs_handle_t my_handle;
    err = nvs_open(NVS_NAMESPACE, NVS_READONLY, &my_handle);
    if (err != ESP_OK) return "Error";
    size_t required_size;
    err = nvs_get_str(my_handle, NVS_KEY_CODE_VERSION, NULL, &required_size);
    if (err != ESP_OK) {
        nvs_close(my_handle);
        return "Not Found";
    }
    char* code_version = new char[required_size];
    err = nvs_get_str(my_handle, NVS_KEY_CODE_VERSION, code_version, &required_size);
    nvs_close(my_handle);
    String verStr = (err == ESP_OK) ? String(code_version) : "Error";
    delete[] code_version;
    return verStr;
}

String getWiFiSSID() {
    esp_err_t err = nvs_flash_init();
    if (err != ESP_OK) return "Error";
    nvs_handle_t my_handle;
    err = nvs_open(NVS_NAMESPACE, NVS_READONLY, &my_handle);
    if (err != ESP_OK) return "Error";
    size_t required_size;
    err = nvs_get_str(my_handle, NVS_KEY_WIFI_SSID, NULL, &required_size);
    if (err != ESP_OK) {
        nvs_close(my_handle);
        return "Not Found";
    }
    char* ssid = new char[required_size];
    err = nvs_get_str(my_handle, NVS_KEY_WIFI_SSID, ssid, &required_size);
    nvs_close(my_handle);
    String ssidStr = (err == ESP_OK) ? String(ssid) : "Error";
    delete[] ssid;
    return ssidStr;
}

// Like handleBadgeRegistration, but returns HTTP result for UI feedback
int handleBadgeRegistrationWithResult() {
    Serial.println("--- Badge Registration Check (with result) ---");
    int httpResponseCode = -1;
    // Check if already registered
    bool alreadyRegistered = isBadgeRegistered();
    // Initialize NVS
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    ESP_ERROR_CHECK(err);
    nvs_handle_t my_handle;
    err = nvs_open(NVS_NAMESPACE, NVS_READWRITE, &my_handle);
    if (err != ESP_OK) {
        Serial.printf("[BR] Error opening NVS: %s\n", esp_err_to_name(err));
        return -2;
    }
    if (WiFi.status() == WL_CONNECTED) {
        Serial.println("[BR] Registering or checking in badge...");
        uint8_t mac[6];
        esp_read_mac(mac, ESP_MAC_WIFI_STA);
        char badge_id[18];
        snprintf(badge_id, sizeof(badge_id), "%02X:%02X:%02X:%02X:%02X:%02X", mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
        String timestamp = ntpManager.getFormattedTimeISO8601();
        String codeVersion = BADGE_VERSION;
        String codeName = BADGE_CODE_NAME;
        String wifiSSID = WiFi.SSID();
        String regTime = getRegistrationTime();
        if (regTime == "Not Found" || regTime == "Error") regTime = timestamp; // fallback for first registration
        String jsonPayload = buildCheckinPayload(badge_id, regTime, timestamp);
        Serial.println("[BR] JSON Payload:");
        Serial.println(jsonPayload);
        httpResponseCode = doCheckinWithRetry(jsonPayload);
        if (httpResponseCode == 200 || httpResponseCode == 201) {
            Serial.println("[BR] Registration/check-in successful. Saving to NVS.");
            nvs_set_i8(my_handle, NVS_KEY_REGISTERED, 1);
            if (!alreadyRegistered) {
                nvs_set_str(my_handle, NVS_KEY_TIME, timestamp.c_str());
            }
            nvs_set_str(my_handle, NVS_KEY_LAST_CHECKIN, timestamp.c_str());
            nvs_set_str(my_handle, NVS_KEY_CODE_VERSION, codeVersion.c_str());
            nvs_set_str(my_handle, NVS_KEY_CODE_NAME, codeName.c_str());
            nvs_set_str(my_handle, NVS_KEY_WIFI_SSID, wifiSSID.c_str());
            nvs_commit(my_handle);
        } else {
            Serial.printf("[BR] Registration/check-in failed. HTTP: %d\n", httpResponseCode);
        }
    } else {
        Serial.println("[BR] No WiFi. Will retry on next boot.");
        httpResponseCode = -3;
    }
    nvs_close(my_handle);

    return httpResponseCode;
}
