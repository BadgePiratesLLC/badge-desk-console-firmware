// Exact integer text with thousands commas, and the matching whole-number
// parser (Nexus 7570e7e5, Kevin 2026-12-30: "our tokens count on desktop
// console needs commas.. so I can see what the real count is easier").
//
// Header-only and free of Arduino/LVGL on purpose so test/number_format_test.cpp
// can compile it with a stock g++.
//
// Why this exists: UsageServer used to turn a JSON number into text with
// "%g" on a float. "%g" keeps 6 significant digits, so 12345678 became
// "1.23457e+07" and the real count was gone before anything was drawn.
#pragma once
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cmath>

namespace NumberFormat {

// Writes `v` as base-10 text, with commas every three digits when `commas`
// is true. Returns the length written, or 0 if it does not fit `len`
// (the buffer is then left as an empty string).
inline size_t formatInt(long long v, char* dst, size_t len, bool commas = true) {
    if (!dst || len == 0) return 0;
    dst[0] = '\0';
    char digits[24];
    // Work in unsigned so LLONG_MIN does not overflow on negation.
    unsigned long long u = v < 0 ? 0ULL - (unsigned long long)v : (unsigned long long)v;
    int nd = 0;
    do { digits[nd++] = (char)('0' + (u % 10)); u /= 10; } while (u);
    size_t outLen = (size_t)nd + (v < 0 ? 1 : 0) + (commas ? (size_t)((nd - 1) / 3) : 0);
    if (outLen + 1 > len) return 0;
    size_t o = 0;
    if (v < 0) dst[o++] = '-';
    for (int i = nd - 1; i >= 0; i--) {
        dst[o++] = digits[i];
        if (commas && i > 0 && i % 3 == 0) dst[o++] = ',';
    }
    dst[o] = '\0';
    return o;
}

// Card value from a JSON number that arrived as a double. Whole numbers are
// printed exactly (commas from 1,000 up); anything with a fraction keeps the
// old "%g" so a sensor reading like 67.45 is untouched. If the comma form is
// too wide for the buffer the plain digits are used, and only then "%g".
inline void formatNumberValue(double d, char* dst, size_t len) {
    if (!dst || len == 0) return;
    if (std::isfinite(d) && d == std::floor(d) && std::fabs(d) < 9.0e15) {
        long long v = (long long)d;
        if (formatInt(v, dst, len, true)) return;
        if (formatInt(v, dst, len, false)) return;
    }
    snprintf(dst, len, "%g", d);
}

// Whole-string numeric check. Accepts "-", digits, optional correctly
// grouped commas ("12,345,678"), optional ".digits". Rejects "24-17",
// "Sun 12:00", "1,23", "12,", "$5". `out` may be null.
inline bool parseWholeNumber(const char* s, double* out) {
    if (!s || !*s) return false;
    char clean[32];
    size_t n = 0;
    const char* p = s;
    if (*p == '-') { clean[n++] = '-'; p++; }
    size_t lead = 0;
    while (p[lead] >= '0' && p[lead] <= '9') lead++;
    if (lead == 0) return false;
    bool grouped = p[lead] == ',';
    if (grouped && lead > 3) return false;
    if (!grouped) {
        for (size_t i = 0; i < lead; i++) { if (n >= sizeof(clean) - 1) return false; clean[n++] = p[i]; }
        p += lead;
    } else {
        for (size_t i = 0; i < lead; i++) { if (n >= sizeof(clean) - 1) return false; clean[n++] = p[i]; }
        p += lead;
        while (*p == ',') {
            p++;
            for (int i = 0; i < 3; i++) {
                if (p[i] < '0' || p[i] > '9') return false;
                if (n >= sizeof(clean) - 1) return false;
                clean[n++] = p[i];
            }
            p += 3;
            if (*p >= '0' && *p <= '9') return false; // 4 digits after a comma
        }
    }
    if (*p == '.') {
        if (n >= sizeof(clean) - 1) return false;
        clean[n++] = *p++;
        size_t frac = 0;
        while (*p >= '0' && *p <= '9') { if (n >= sizeof(clean) - 1) return false; clean[n++] = *p++; frac++; }
        if (frac == 0) return false;
    }
    if (*p != '\0') return false;
    clean[n] = '\0';
    if (out) *out = strtod(clean, nullptr);
    return true;
}

} // namespace NumberFormat
