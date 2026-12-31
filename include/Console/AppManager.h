#pragma once
#include "Console/IApp.h"
#include "Console/RoomRemoteCore.h"

// Switches between registered apps using the rotary encoder; routes touch
// events to whichever app is currently on screen. See IApp.h for the
// per-app contract. Registration list lives in AppManager.cpp (APP_LIST) —
// that is the one line a new app adds.
namespace AppManager {

// Builds the app-switcher chrome (header + content container) under root,
// enters app 0, and wires up the rotary encoder + touch input callbacks.
// Call once from setup(), after LVGL and the encoder/touch drivers are up.
void init(lv_obj_t* root);

// Call every loop() iteration. Cheap when nothing changed.
void tick();

// Route a raw touch point (screen coords) to the active app. The console
// main loop calls this from its own touch read callback so IApp authors
// never touch LVGL indev plumbing directly.
void routeTouch(lv_point_t point);

// ---- Home screen (Nexus 3844dcbc) ---------------------------------------
// Which screen the console starts on and returns to: Classic tiles (today's
// layout, the default and what every console is on until someone changes it)
// or the TV Room remote. Stored in NVS ("console"/"home"); a blank or
// unreadable value means Classic. Changing it never touches cards, pairing,
// Wi-Fi or any other setting.
RoomRemoteCore::HomeScreen homeScreen();
void setHomeScreen(RoomRemoteCore::HomeScreen h);   // persists, does not switch screens

// Shows the home screen that is currently chosen (Classic grid or TV Room).
void showHome();
// TV Room's gear: leaves the remote and opens Settings.
void openSettingsFromRemote();

} // namespace AppManager
