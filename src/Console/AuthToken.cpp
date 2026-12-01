#include "Console/AuthToken.h"
#include <Preferences.h>
#include <esp_system.h>
#include <time.h>

namespace AuthToken {

namespace {
constexpr const char* kNamespace = "console_auth";
// Pre-Nexus-489a4cd5 schema: the token and the "have we done the one-time
// 2.2.2->2.2.3 rotation yet" bit lived in two separate keys, written by two
// separate prefs.put() calls. Read only, now, to migrate an already-good
// pairing forward — see the kKeyState comment below for why writing them
// separately was the actual bug.
constexpr const char* kKeyTokenLegacy = "token";
constexpr const char* kKeyRotatedLegacy = "rot222";
// The current token, as the one and only persisted fact: this key's mere
// presence means "a token has been generated and durably committed — hand
// it out forever, no further rotation needed". Nexus 489a4cd5: the old
// token/rot222 pair could land half-written — e.g. the token committed but
// a crash, reset, or a transient NVS write failure (more likely than it
// sounds: CardStore rewrites a multi-KB blob in this same NVS partition on
// every single card push) landed between the two prefs.put() calls and lost
// the rot222 write. That left "token persisted, rotated-flag not" on disk,
// so the NEXT boot saw a non-empty token with rotated=false and rotated
// again — discarding the token whatever host had just paired against,
// forever, on every reboot that happened to land there. One key means one
// write means no window where the two facts can disagree.
constexpr const char* kKeyState = "state";
// Nexus 7175f3fc: separate facts, separate keys, each written at most once
// and never required to agree with each other the way token/rot222 did —
// losing one write here just means "connection detail view shows a little
// less," never a bad rotation.
constexpr const char* kKeyPaired = "paired";
constexpr const char* kKeyTokenEpoch = "tok_at";
constexpr size_t kTokenBytes = 16; // 32 hex chars — plenty of entropy, still short enough to copy by hand
constexpr uint8_t kCommitAttempts = 3; // read-back-verified retries against a transient NVS write failure

constexpr uint32_t kPairCodeValidMs = 5UL * 60UL * 1000UL;
constexpr uint32_t kLockoutMs = 5UL * 60UL * 1000UL;
constexpr uint8_t kMaxWrongAttempts = 5;

String token;

String pairCode;            // "" when no code has ever been generated
uint32_t pairCodeExpiresAt = 0; // millis() deadline; meaningless while pairCode is ""
bool pairCodeUsed = false;

uint8_t wrongAttempts = 0;
uint32_t lockoutUntil = 0; // millis() deadline; 0 means not locked out

bool everPairedFlag = false;
uint32_t tokenEpoch = 0; // 0 = unknown; see noteClockSyncedAt()

String randomHexToken(size_t numBytes) {
    String out;
    out.reserve(numBytes * 2);
    for (size_t i = 0; i < numBytes; i++) {
        uint8_t b = (uint8_t)(esp_random() & 0xFF);
        char buf[3];
        snprintf(buf, sizeof(buf), "%02x", b);
        out += buf;
    }
    return out;
}

String randomPairCode() {
    uint32_t v = esp_random() % 1000000UL;
    char buf[7];
    snprintf(buf, sizeof(buf), "%06lu", (unsigned long)v);
    return String(buf);
}

// Writes value to kKeyState and reads it straight back to confirm it
// actually landed, retrying a few times before giving up. Preferences'
// put*() calls don't report a write that silently didn't take (e.g. the
// NVS partition had no free page to swap into at that instant) any
// differently from one that did — this is the only way begin() can tell
// the difference, and the only way it can promise "fires exactly once,
// ever" rather than "fires once, usually".
bool commitState(Preferences& prefs, const String& value) {
    for (uint8_t attempt = 0; attempt < kCommitAttempts; attempt++) {
        prefs.putString(kKeyState, value);
        if (prefs.getString(kKeyState, "") == value) return true;
    }
    return false;
}

// Plain == on String short-circuits on the first mismatched byte, leaking
// timing info proportional to the matching prefix length. Not a practical
// risk over LAN/WiFi jitter against a 128-bit token, but a public reviewer
// will flag it on sight (Nexus f61a7772) — constant-time compare costs
// nothing here.
bool constantTimeEquals(const String& a, const String& b) {
    if (a.length() != b.length()) return false;
    uint8_t diff = 0;
    for (size_t i = 0; i < a.length(); i++) {
        diff |= (uint8_t)a[i] ^ (uint8_t)b[i];
    }
    return diff == 0;
}
} // namespace

void begin() {
    Preferences prefs;
    prefs.begin(kNamespace, false);
    token = prefs.getString(kKeyState, "");
    everPairedFlag = prefs.getBool(kKeyPaired, false);
    tokenEpoch = prefs.getUInt(kKeyTokenEpoch, 0);

    if (token.isEmpty()) {
        // No committed token yet. Either a genuinely fresh device, or one
        // still on the old split token/rot222 schema — in which case a
        // token that's already past its one-time rotation gets carried
        // forward as-is (no reason to force yet another re-pair for a
        // pairing that was already good), and one that isn't gets rotated
        // here, same as before, just committed as a single fact this time.
        String legacyToken = prefs.getString(kKeyTokenLegacy, "");
        bool legacyRotated = prefs.getBool(kKeyRotatedLegacy, false);
        String newToken = (!legacyToken.isEmpty() && legacyRotated)
            ? legacyToken
            : randomHexToken(kTokenBytes);

        if (commitState(prefs, newToken)) {
            token = newToken;
        } else {
            // Couldn't persist it. Use it for this boot anyway — a token
            // nobody has yet is still better than refusing every request —
            // but don't pretend this is done: kKeyState is still empty on
            // disk, so the next boot will see that and try the exact same
            // commit again, instead of silently believing a write that
            // never actually happened.
            token = newToken;
            Serial.println("[AuthToken] WARNING: could not persist the device token to NVS after retries — it will not survive a reboot until this succeeds.");
        }
    }
    prefs.end();
}

const String& get() {
    return token;
}

bool requireValid(WebServer& server) {
    String supplied = server.header("X-Auth-Token");
    if (token.isEmpty() || supplied.isEmpty() || !constantTimeEquals(supplied, token)) {
        server.send(401, "text/plain", "unauthorized");
        return false;
    }
    return true;
}

String generatePairCode() {
    pairCode = randomPairCode();
    pairCodeExpiresAt = millis() + kPairCodeValidMs;
    pairCodeUsed = false;
    return pairCode;
}

bool pairCodeActive() {
    return !pairCode.isEmpty() && !pairCodeUsed && (int32_t)(millis() - pairCodeExpiresAt) < 0;
}

uint32_t pairCodeMsRemaining() {
    if (!pairCodeActive()) return 0;
    return pairCodeExpiresAt - millis();
}

const String& currentPairCode() {
    static const String kEmpty = "";
    return pairCodeActive() ? pairCode : kEmpty;
}

bool isLockedOut() {
    return lockoutUntil != 0 && (int32_t)(millis() - lockoutUntil) < 0;
}

uint32_t lockoutMsRemaining() {
    if (!isLockedOut()) return 0;
    return lockoutUntil - millis();
}

bool pairCodeConsumed() {
    return pairCodeUsed;
}

PairResult exchangePairCode(const String& code, String& outToken) {
    if (isLockedOut()) return PairResult::LockedOut;

    if (!pairCodeActive()) return PairResult::Expired;

    if (code != pairCode) {
        wrongAttempts++;
        if (wrongAttempts >= kMaxWrongAttempts) {
            lockoutUntil = millis() + kLockoutMs;
            wrongAttempts = 0;
        }
        return PairResult::BadCode;
    }

    pairCodeUsed = true;
    wrongAttempts = 0;
    outToken = token;

    if (!everPairedFlag) {
        Preferences prefs;
        prefs.begin(kNamespace, false);
        prefs.putBool(kKeyPaired, true);
        prefs.end();
        everPairedFlag = true;
    }

    return PairResult::Ok;
}

bool everPaired() {
    return everPairedFlag;
}

void noteClockSyncedAt(uint32_t epochSeconds) {
    if (tokenEpoch != 0) return; // already have an anchor, this boot or an earlier one
    Preferences prefs;
    prefs.begin(kNamespace, false);
    prefs.putUInt(kKeyTokenEpoch, epochSeconds);
    prefs.end();
    tokenEpoch = epochSeconds;
}

bool tokenAgeSeconds(uint32_t* outSeconds) {
    if (tokenEpoch == 0) return false;
    uint32_t nowEpoch = (uint32_t)time(nullptr);
    if (nowEpoch < tokenEpoch) return false; // clock moved backwards somehow — don't report a negative age
    *outSeconds = nowEpoch - tokenEpoch;
    return true;
}

void factoryReset() {
    Preferences prefs;
    prefs.begin(kNamespace, false);
    prefs.clear();
    prefs.end();

    token = "";
    pairCode = "";
    pairCodeExpiresAt = 0;
    pairCodeUsed = false;
    wrongAttempts = 0;
    lockoutUntil = 0;
    everPairedFlag = false;
    tokenEpoch = 0;
}

} // namespace AuthToken
