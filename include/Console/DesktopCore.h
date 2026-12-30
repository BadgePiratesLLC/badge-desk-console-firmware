#pragma once
#include <stdint.h>
#include <string>

// Named-desktop storage state machine (Nexus 799184b1, docs/DESKTOPS.md in
// badge-console-host). Arduino-free so it is unit tested with plain g++
// (test/desktop_core_test.cpp), including a power cut at every write.
//
// A "desktop" here is an opaque serialized JSON object (name, kind, tiles,
// cardOverrides, display). DesktopStore.cpp validates it; this layer only
// keeps three slots and moves between them safely:
//   current   what is running (carries its own revision, so doc+revision
//             change in ONE write)
//   previous  what ran before the last switch (the "go back" target)
//   staged    a fully written candidate that has NOT been switched to
// A stage never changes current. A commit switches only when the staged copy
// is complete and matches the checksum the host verified. Every write is a
// single atomic storage write; the order of writes in commit/rollback means a
// cut at any point leaves the old desktop running.
namespace DesktopCore {

class Storage {
public:
    virtual ~Storage() {}
    virtual bool read(const char* key, std::string& out) = 0;   // false = absent
    virtual bool write(const char* key, const std::string& v) = 0; // atomic, false = failed
    virtual bool erase(const char* key) = 0;
};

typedef std::string (*HashFn)(const std::string& doc); // hex sha256 of the doc text

struct Slot {
    bool present = false;
    uint32_t revision = 0;
    uint32_t at = 0;      // unix seconds when it was switched away from / in, 0 = clock unknown
    std::string doc;
};

struct Result {
    int status = 200;     // HTTP-ish: 200 ok, 409 conflict, 413 too big, 500 storage failed
    std::string error;
    std::string checksum;
    uint32_t revision = 0;
};

constexpr size_t MAX_DOC_BYTES = 3500; // stays inside one NVS string value (4000)

class Core {
public:
    Core(Storage& s, HashFn h) : store_(s), hash_(h) {}
    // Loads the slots. If nothing is stored yet, `defaultDoc` becomes revision 1.
    bool begin(const std::string& defaultDoc);
    const Slot& current() const { return cur_; }
    const Slot& previous() const { return prev_; }
    bool canGoBack() const { return prev_.present && prev_.revision < cur_.revision && prev_.doc != cur_.doc; }

    Result stage(uint32_t baseRevision, const std::string& stageId, const std::string& doc);
    Result commit(const std::string& stageId, const std::string& checksum, uint32_t now);
    Result rollback(uint32_t now);
    // Edit made on the console itself: becomes the new current, old one kept as previous.
    Result localEdit(const std::string& doc, uint32_t now);

private:
    bool load(const char* key, Slot& out);
    bool save(const char* key, const Slot& s);
    Result switchTo(const std::string& doc, uint32_t now);
    Storage& store_;
    HashFn hash_;
    Slot cur_, prev_;
};

} // namespace DesktopCore
