#pragma once
#include "Console/IApp.h"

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

} // namespace AppManager
