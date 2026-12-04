#pragma once
#include <Arduino.h>

// Background OTA manifest polling, off the UI/LVGL task (Nexus ad98fbf6).
// OTA::checkForNewerVersion() is a blocking HTTPS GET with a 4s timeout -
// Nexus de310768 already established that kind of call has no business
// running on the task that also drives lv_timer_handler(), and a 6-hourly
// background check plus an on-demand "Check for update" tap both need to
// run it. Mirrors ActionWorker's own task/queue shape for the same reason;
// see ActionWorker.cpp's workerTask() comment.
//
// begin() also registers three token-gated routes on UsageServer's shared
// listener (same AuthToken::requireValid() gate /cards uses), so the
// host's per-device "Update now" button (Jared: "authenticated remote
// check/apply update now endpoint, token-gated like /cards") doesn't need
// physical access to the badge:
//   GET  /ota-status — {"currentVersion","availableVersion" (or null),
//                       "checking","autoInstall" (night-schedule on/off),
//                       "nextWindow" (e.g. "23:00-07:00", or null if
//                       autoInstall is false)}.
//   POST /ota-check  — kicks off an out-of-cycle check; non-blocking,
//                       poll /ota-status afterward for the result.
//   POST /ota-update — installs the version /ota-status last reported as
//                       available. Blocks until done, same as the
//                       on-device tap; a success ends in ESP.restart() so
//                       the connection just drops rather than a response
//                       ever being sent — callers should treat that the
//                       same as a 200. 409 if nothing is known available;
//                       502 if the download/flash failed (badge is still
//                       on its current, unmodified firmware).
namespace OtaWorker {
    // Starts the background task and registers the routes above. Call
    // once, after UsageServer::begin() (so the shared listener this
    // registers onto already has its own setup/routes decided) and after
    // OTA::checkOTABootSafe() (so the one-shot boot check isn't racing
    // this task's own first manifest GET).
    void begin();

    // Enqueues an out-of-cycle manifest check (the Settings/header-detail
    // "Check for update" button). Non-blocking; returns false if a check
    // (manual or the periodic one) is already in flight rather than
    // queueing a second one.
    bool requestCheckNow();

    // True while a check (periodic or manual) is actively in flight.
    bool checkInFlight();

    // Fills outVersion and returns true if the last completed check found
    // a version newer than BADGE_VERSION; false (outVersion untouched) if
    // the badge is up to date or no check has completed yet. Safe to call
    // from the UI task - the worker only ever writes this with a plain
    // store, same as ActionWorker's lastResult/haveLastResult.
    bool availableVersion(String& outVersion);
}
