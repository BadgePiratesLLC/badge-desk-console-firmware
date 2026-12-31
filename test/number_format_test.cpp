// Host-side checks for NumberFormat.h — Nexus 7570e7e5.
//
//   g++ -std=c++17 -I include -o /tmp/number_format_test test/number_format_test.cpp
//   /tmp/number_format_test
//
// Group 1 is the CONTROL: the old UsageServer code ("%g" on a float). It must
// fail the real-count cases, proving this test can fail. Group 2 is the new
// path (NumberFormat::formatNumberValue). Group 3 checks parseWholeNumber,
// which the tile's shorten-to-12.3M step relies on, including the strings
// that must never be treated as numbers.
#include <cstdio>
#include <cstring>
#include "Console/NumberFormat.h"

static int failures = 0;
static void check(bool ok, const char* what, const char* got, const char* want) {
    if (!ok) { failures++; printf("FAIL %-34s got \"%s\" want \"%s\"\n", what, got, want); }
    else printf("ok   %-34s \"%s\"\n", what, got);
}

static void oldValue(char* dst, size_t n, double d) { snprintf(dst, n, "%g", (float)d); }

int main() {
    struct Case { double in; const char* want; } cases[] = {
        {0, "0"}, {999, "999"}, {1000, "1,000"}, {999999, "999,999"},
        {1000000, "1,000,000"}, {12345678, "12,345,678"},
        {9999999999.0, "9,999,999,999"}, {-1234567, "-1,234,567"}, {-5, "-5"},
        {67.45, "67.45"}, {-0.5, "-0.5"},
    };
    char buf[16];

    printf("-- control: OLD code must FAIL the large-count cases --\n");
    int oldFailsOnCounts = 0;
    for (auto& c : cases) {
        oldValue(buf, sizeof(buf), c.in);
        bool same = strcmp(buf, c.want) == 0;
        if (!same && (c.in >= 1000 || c.in <= -1000)) oldFailsOnCounts++;
        printf("old  %-14.10g -> \"%s\"%s\n", c.in, buf, same ? "" : "   (differs from wanted)");
    }
    // 1,000 .. 9,999,999,999 and -1,234,567: six large-count cases.
    if (oldFailsOnCounts < 5) { failures++; printf("FAIL control: old code unexpectedly right on %d/6 counts\n", 6 - oldFailsOnCounts); }
    oldValue(buf, sizeof(buf), 12345678);
    check(strcmp(buf, "1.23457e+07") == 0, "control: old 12345678", buf, "1.23457e+07");

    printf("-- new: formatNumberValue --\n");
    for (auto& c : cases) {
        NumberFormat::formatNumberValue(c.in, buf, sizeof(buf));
        check(strcmp(buf, c.want) == 0, "formatNumberValue", buf, c.want);
    }
    NumberFormat::formatNumberValue(99999999999999.0, buf, sizeof(buf)); // 14 digits + 4 commas > 15 chars: plain digits
    check(strcmp(buf, "99999999999999") == 0, "too wide for commas -> plain digits", buf, "99999999999999");

    printf("-- new: parseWholeNumber --\n");
    struct P { const char* s; bool ok; double v; } ps[] = {
        {"0", true, 0}, {"999", true, 999}, {"1,000", true, 1000}, {"999,999", true, 999999},
        {"1,000,000", true, 1000000}, {"12,345,678", true, 12345678},
        {"9,999,999,999", true, 9999999999.0}, {"-1,234,567", true, -1234567},
        {"67.45", true, 67.45}, {"1,234.5", true, 1234.5}, {"4012", true, 4012},
        {"24-17", false, 0}, {"Sun 12:00", false, 0}, {"L 10-13", false, 0}, {"+0.5%", false, 0},
        {"1,23", false, 0}, {"12,", false, 0}, {",123", false, 0}, {"1234,567", false, 0},
        {"", false, 0}, {"-", false, 0}, {"1.", false, 0}, {"1e5", false, 0}, {"ON", false, 0},
        {"08:14", false, 0},
    };
    for (auto& p : ps) {
        double v = -1;
        bool ok = NumberFormat::parseWholeNumber(p.s, &v);
        bool good = ok == p.ok && (!ok || v == p.v);
        char got[40]; snprintf(got, sizeof(got), ok ? "number %.10g" : "not a number", v);
        char want[40]; snprintf(want, sizeof(want), p.ok ? "number %.10g" : "not a number", p.v);
        check(good, p.s[0] ? p.s : "(empty)", got, want);
    }

    printf("\n%s (%d failure%s)\n", failures ? "FAILED" : "ALL PASSED", failures, failures == 1 ? "" : "s");
    return failures ? 1 : 0;
}
