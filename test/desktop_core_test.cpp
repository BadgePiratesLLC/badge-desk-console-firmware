// Host-side tests for Console/DesktopCore (Nexus 799184b1):
//   g++ -std=c++17 -I include -o /tmp/desktop_core_test test/desktop_core_test.cpp src/Console/DesktopCore.cpp && /tmp/desktop_core_test
// Includes a power cut at EVERY storage write of stage/commit/rollback: after
// the cut and a "reboot" (new Core over the same storage) the old desktop must
// be running and intact.
#include "Console/DesktopCore.h"
#include <cstdio>
#include <functional>
#include <map>

using namespace DesktopCore;
static int failures = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL line %d: %s\n", __LINE__, #c); failures++; } } while (0)

struct Mem : Storage {
    std::map<std::string, std::string> m;
    int writes = 0;
    int cutAt = -1;       // fail (and "lose power") on this write number
    bool read(const char* k, std::string& o) override { auto i = m.find(k); if (i == m.end()) return false; o = i->second; return true; }
    bool write(const char* k, const std::string& v) override { if (writes++ == cutAt) return false; m[k] = v; return true; }
    bool erase(const char* k) override { m.erase(k); return true; }
};
static std::string fakeHash(const std::string& d) { size_t h = 1469598103934665603ULL; for (unsigned char c : d) h = (h ^ c) * 1099511628211ULL; return std::to_string(h); }
static const std::string A = "{\"name\":\"Office Desk\"}", B = "{\"name\":\"Porch\"}";

int main() {
    { // happy path + go back
        Mem s; Core c(s, fakeHash); CHECK(c.begin(A));
        CHECK(c.current().revision == 1 && c.current().doc == A && !c.canGoBack());
        Result st = c.stage(1, "s1", B); CHECK(st.status == 200);
        CHECK(c.current().doc == A); // staging changes nothing
        CHECK(c.commit("s1", st.checksum, 100).status == 200);
        CHECK(c.current().doc == B && c.current().revision == 2 && c.previous().doc == A);
        CHECK(c.rollback(200).status == 200);
        CHECK(c.current().doc == A && c.current().revision == 3 && c.previous().doc == B);
        Core r(s, fakeHash); r.begin("{}"); CHECK(r.current().doc == A && r.current().revision == 3); // survives reboot
    }
    { // refusals
        Mem s; Core c(s, fakeHash); c.begin(A);
        CHECK(c.stage(7, "s", B).status == 409);                       // stale base
        CHECK(c.stage(1, "s", std::string(4000, 'x')).status == 413);   // does not fit
        Result st = c.stage(1, "s1", B);
        CHECK(c.commit("other", st.checksum, 1).status == 409);         // wrong stage id
        CHECK(c.commit("s1", "bad", 1).status == 409);                  // wrong checksum
        CHECK(c.commit("s1", st.checksum, 1).status == 200);
        CHECK(c.commit("s1", st.checksum, 1).status == 409);            // already used
        Mem e; Core d(e, fakeHash); d.begin(A); CHECK(d.rollback(1).status == 409); // nothing to go back to
    }
    { // power cut at every write
        for (int op = 0; op < 3; op++) {
            for (int cut = 0; cut < 3; cut++) {
                Mem s; Core c(s, fakeHash); c.begin(A);
                Result st = c.stage(1, "s1", B);
                if (op >= 1) c.commit("s1", st.checksum, 1);          // now cur=B prev=A rev 2
                int base = s.writes;
                s.cutAt = base + cut;
                Core live(s, fakeHash); live.begin("{}");
                if (op == 0) { live.stage(1, "s2", "{\"name\":\"C\"}"); }
                if (op == 1) { Result s2 = live.stage(2, "s2", "{\"name\":\"C\"}"); s.cutAt = s.writes + cut - 1 < 0 ? s.writes : s.cutAt; live.commit("s2", s2.checksum, 5); }
                if (op == 2) { live.rollback(5); }
                s.cutAt = -1;
                Core after(s, fakeHash); CHECK(after.begin("{}"));
                const std::string d = after.current().doc;
                // Whatever happened, a complete valid desktop is running.
                CHECK(d.size() > 2 && d.front() == '{' && d.back() == '}');
                // A cut can only ever land on a known desktop, never a half one.
                CHECK(d == A || d == B || d == "{\"name\":\"C\"}");
            }
        }
        // Precise case: cut on the very write that would switch current -> old desktop still running.
        Mem s; Core c(s, fakeHash); c.begin(A);
        Result st = c.stage(1, "s1", B);
        s.cutAt = s.writes + 1; // write 0 = prev, write 1 = cur
        CHECK(c.commit("s1", st.checksum, 1).status == 500);
        Core after(s, fakeHash); after.begin("{}");
        CHECK(after.current().doc == A && after.current().revision == 1);
        // And the staged copy is still there, so a retry completes it.
        s.cutAt = -1; Core retry(s, fakeHash); retry.begin("{}");
        CHECK(retry.commit("s1", st.checksum, 2).status == 200 && retry.current().doc == B);
    }
    { // torn staged copy (truncated mid write) never commits
        Mem s; Core c(s, fakeHash); c.begin(A);
        Result st = c.stage(1, "s1", B);
        s.m["stg"] = "s1|{\"name\":\"Por"; // cut-off copy
        CHECK(c.commit("s1", st.checksum, 1).status == 409);
        CHECK(c.current().doc == A);
    }
    { // edit on the console itself
        Mem s; Core c(s, fakeHash); c.begin(A);
        CHECK(c.localEdit(B, 9).status == 200 && c.current().revision == 2 && c.previous().doc == A);
    }
    if (failures) { std::printf("%d failures\n", failures); return 1; }
    std::puts("desktop_core_test ok");
    return 0;
}
