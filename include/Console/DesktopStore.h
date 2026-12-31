#pragma once
#include <ArduinoJson.h>
#include <WebServer.h>
#include "Console/DesktopView.h"

// Named desktops on the console (Nexus 799184b1). Storage/state machine is
// DesktopCore (host tested); this wraps it with NVS, sha256, JSON validation
// and the token-gated HTTP routes. See docs/DESKTOPS.md in badge-console-host.
namespace DesktopStore {
void begin();                              // load from NVS (creates revision 1 on first boot)
void registerRoutes(WebServer& server);    // GET /desktop, POST /desktop/stage|commit|rollback
const char* name();                        // running desktop's name
uint32_t revision();
void addToDeviceJson(JsonDocument& resp);  // desktop, desktopRevision, board, lastStart, mac
bool goBack();                             // same as POST /desktop/rollback, for the console's own settings
bool canGoBack();
// What the running desktop means on screen (tiles, order, colours). Unmanaged
// (never sent a desktop) = show everything as before.
const DesktopView::View& currentView();
uint32_t viewVersion();      // bumps when the applied desktop changes: CardApp rebuilds its grid
uint32_t appliedRevision();  // revision actually applied to the screen/settings
}
