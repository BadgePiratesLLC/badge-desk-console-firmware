#include "Console/DeviceName.h"
#include <Preferences.h>
#include <WiFi.h>

namespace DeviceName {

namespace {
constexpr const char* kNamespace = "device_cfg";
constexpr const char* kKeyName = "name";
constexpr uint8_t kCommitAttempts = 3; // same read-back-verified retry AuthToken::commitState() uses

String cached; // "" means "not loaded / no name ever persisted" — get() always resolves this to the default

String macSuffix() {
    uint64_t mac = ESP.getEfuseMac();
    char buf[5];
    snprintf(buf, sizeof(buf), "%04X", (unsigned)(mac & 0xFFFFu));
    return String(buf);
}

String defaultName() {
    return "Desk Console " + macSuffix();
}

String trimmed(const String& s) {
    String out = s;
    out.trim();
    return out;
}
} // namespace

void begin() {
    Preferences prefs;
    prefs.begin(kNamespace, true);
    cached = prefs.getString(kKeyName, "");
    prefs.end();
}

const String& get() {
    static String resolved;
    resolved = cached.isEmpty() ? defaultName() : cached;
    return resolved;
}

bool setAndPersist(const String& name) {
    String clean = trimmed(name);
    if (clean.isEmpty() || clean.length() > MAX_LEN) return false;

    Preferences prefs;
    prefs.begin(kNamespace, false);
    bool committed = false;
    for (uint8_t attempt = 0; attempt < kCommitAttempts; attempt++) {
        prefs.putString(kKeyName, clean);
        if (prefs.getString(kKeyName, "") == clean) { committed = true; break; }
    }
    prefs.end();
    if (!committed) return false;

    cached = clean;
    return true;
}

String sanitizeForHostnameLabel(const String& name) {
    String lower = name;
    lower.toLowerCase();
    String out;
    out.reserve(lower.length());
    bool lastWasDash = false;
    for (size_t i = 0; i < lower.length(); i++) {
        char c = lower[i];
        bool ok = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9');
        if (ok) {
            out += c;
            lastWasDash = false;
        } else if (!lastWasDash && out.length() > 0) {
            out += '-';
            lastWasDash = true;
        }
    }
    while (out.endsWith("-")) out.remove(out.length() - 1);

    // "desk console whatever" -> slug "desk-console-whatever" -> strip the
    // product-prefix part so Mdns.h's own "desk-console-" prefix doesn't
    // double up for a unit still on its default name.
    const char* kPrefix = "desk-console-";
    const char* kBare = "desk-console";
    if (out.startsWith(kPrefix)) {
        out = out.substring(strlen(kPrefix));
    } else if (out == kBare) {
        out = "";
    }
    return out;
}

void clearPersisted() {
    Preferences prefs;
    prefs.begin(kNamespace, false);
    prefs.clear();
    prefs.end();
    cached = "";
}

} // namespace DeviceName
