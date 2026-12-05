#pragma once

// BADGE_VERSION drives the OTA manifest and the check-in payload.
//
// ⚠ The OTA manifest encodes this as a PACKED INTEGER: 2.0.0 -> 200, decoded by
// the client as major=v/100, minor=(v/10)%10, patch=v%10. MINOR AND PATCH CANNOT
// EXCEED 9. write_version.py refuses to build a release the format cannot
// round-trip rather than publish a manifest that decodes to a different version
// than the one built. Replacing this encoding is tracked in CHANGELOG.md.
//
// Bumping this is step 1 of the release process in CHANGELOG.md. Publishing
// happens on a git tag, not on merge.
#define BADGE_VERSION "2.5.8"

// ⚠ LOAD-BEARING. This is the OTA namespace (s3://bpotaupdates/<name>/) AND the
// grouping key on the badge dashboard.
//
// It encodes the HARDWARE TARGET, not just the code line, because that is the
// dangerous axis. Older badges are 4MB and 8MB parts without PSRAM; this is the
// first 16MB N16R2. An image built against a 16MB partition table and PSRAM
// enabled is not merely wrong on a 4MB board, it will not boot. Namespacing by
// part number means a 4MB badge can never be offered a 16MB image, no matter
// who publishes what.
//
// Future lines get their own: QA-N8, QA-N4, and so on. Never reuse a name
// across different flash or PSRAM configurations.
//
// The desk console (env:desk_console, Nexus 7ea89cbf/71d79183) builds the
// SAME HAL and board target but a different product (console_main.cpp, not
// main.cpp) — it must NOT share this namespace. A desk-console OTA publish
// under "QA-N16R2" would be offered to real QA conference badges running the
// self-test firmware as an "update", which is exactly the collision this file
// exists to prevent. platformio.ini defines BADGE_CODE_NAME_OVERRIDE for
// env:desk_console; this falls back to the QA badge name otherwise.
#ifdef BADGE_CODE_NAME_OVERRIDE
#define BADGE_CODE_NAME BADGE_CODE_NAME_OVERRIDE
#else
#define BADGE_CODE_NAME "QA-N16R2"
#endif
