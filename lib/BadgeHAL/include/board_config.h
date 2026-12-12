// board_config.h — selects which badge's hardware profile this build targets.
//
// Nexus ef0a4116: before this split, this file WAS a single hardcoded board
// profile (CC15's), inlined with comments explaining which badge it
// currently described. The desk console's three supported badges (CC13,
// CC14, CC15) are stuffed differently — one shared file can't describe all
// three without silently lying to whichever one isn't the current default,
// which is exactly what happened: env:desk_console built CC13 hardware
// (live nav buttons) against CC15's board_config.h (HAS_BUTTONS 0).
//
// Each [env:...] in platformio.ini sets exactly one of BOARD_PROFILE_CC13 /
// _CC14 / _CC15 as a build flag. Default (no flag set) is CC13 — the board
// the desk console is being developed and bench-flashed on today.
//
// See runbooks/design/desk-console-cc13-cc14-cc15-delta.md (agent-repo) for
// the full hardware delta table this split is built from.
#pragma once

#if defined(BOARD_PROFILE_CC14)
#include "board_profile_cc14.h"
#elif defined(BOARD_PROFILE_CC15)
#include "board_profile_cc15.h"
#else
#include "board_profile_cc13.h"
#endif
