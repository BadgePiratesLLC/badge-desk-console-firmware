#include "Console/DesktopCore.h"
#include <stdlib.h>

namespace DesktopCore {

// Slot wire form: "<revision>|<at>|<doc>" — one string, one atomic write.
bool Core::load(const char* key, Slot& out) {
    std::string raw;
    if (!store_.read(key, raw)) return false;
    size_t a = raw.find('|');
    size_t b = a == std::string::npos ? a : raw.find('|', a + 1);
    if (b == std::string::npos) return false; // torn / unknown shape: treat as absent
    char* end = nullptr;
    unsigned long rev = strtoul(raw.c_str(), &end, 10);
    if (end != raw.c_str() + a || rev == 0) return false;
    out.revision = (uint32_t)rev;
    out.at = (uint32_t)strtoul(raw.c_str() + a + 1, nullptr, 10);
    out.doc = raw.substr(b + 1);
    out.present = !out.doc.empty() && out.doc.front() == '{' && out.doc.back() == '}';
    return out.present;
}

bool Core::save(const char* key, const Slot& s) {
    return store_.write(key, std::to_string(s.revision) + "|" + std::to_string(s.at) + "|" + s.doc);
}

bool Core::begin(const std::string& defaultDoc) {
    cur_ = Slot(); prev_ = Slot();
    if (!load("cur", cur_)) {
        cur_ = Slot(); cur_.present = true; cur_.revision = 1; cur_.doc = defaultDoc;
        if (!save("cur", cur_)) return false;
    }
    load("prev", prev_);
    return true;
}

Result Core::stage(uint32_t baseRevision, const std::string& stageId, const std::string& doc) {
    Result r;
    if (doc.size() > MAX_DOC_BYTES) { r.status = 413; r.error = "does not fit"; return r; }
    if (baseRevision != cur_.revision) { r.status = 409; r.error = "stale revision"; return r; }
    if (stageId.empty() || stageId.find('|') != std::string::npos) { r.status = 400; r.error = "bad stageId"; return r; }
    // The staged slot is written whole, to its own key. It never touches cur/prev.
    if (!store_.write("stg", stageId + "|" + doc)) { r.status = 500; r.error = "storage failed"; return r; }
    r.checksum = hash_(doc);
    r.revision = cur_.revision;
    return r;
}

Result Core::switchTo(const std::string& doc, uint32_t now) {
    Result r;
    // 1. previous <- current. A cut here leaves current untouched.
    Slot p = cur_; p.at = now;
    if (!save("prev", p)) { r.status = 500; r.error = "storage failed"; return r; }
    // 2. current <- new doc at revision+1, in one write. A cut before this line = old desktop still running.
    Slot n; n.present = true; n.revision = cur_.revision + 1; n.at = now; n.doc = doc;
    if (!save("cur", n)) { r.status = 500; r.error = "storage failed"; return r; }
    prev_ = p; cur_ = n;
    r.revision = cur_.revision;
    return r;
}

Result Core::commit(const std::string& stageId, const std::string& checksum, uint32_t now) {
    Result r;
    std::string raw;
    if (!store_.read("stg", raw)) { r.status = 409; r.error = "nothing staged"; return r; }
    size_t bar = raw.find('|');
    if (bar == std::string::npos || raw.substr(0, bar) != stageId) { r.status = 409; r.error = "nothing staged"; return r; }
    std::string doc = raw.substr(bar + 1);
    if (doc.empty() || doc.front() != '{' || doc.back() != '}' || hash_(doc) != checksum) {
        r.status = 409; r.error = "nothing staged"; return r;
    }
    r = switchTo(doc, now);
    if (r.status == 200) store_.erase("stg");
    return r;
}

Result Core::rollback(uint32_t now) {
    Result r;
    if (!canGoBack()) { r.status = 409; r.error = "no previous"; return r; }
    return switchTo(prev_.doc, now);
}

Result Core::localEdit(const std::string& doc, uint32_t now) {
    Result r;
    if (doc.size() > MAX_DOC_BYTES) { r.status = 413; r.error = "does not fit"; return r; }
    return switchTo(doc, now);
}

} // namespace DesktopCore
