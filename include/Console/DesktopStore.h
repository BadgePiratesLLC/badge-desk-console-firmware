#pragma once
#include <ArduinoJson.h>
#include <WebServer.h>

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
}
