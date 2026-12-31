#pragma once
// Host-sim stand-in for include/Console/AppManager.h (Nexus 3844dcbc): CardApp
// only reads/writes the chosen home screen and asks to go home. The real one
// persists to NVS and swaps apps; here it is one variable.
#include "Console/RoomRemoteCore.h"
namespace AppManager {
inline RoomRemoteCore::HomeScreen simHome = RoomRemoteCore::HomeScreen::Classic;
inline RoomRemoteCore::HomeScreen homeScreen() { return simHome; }
inline void setHomeScreen(RoomRemoteCore::HomeScreen h) { simHome = h; }
inline void showHome() {}
inline void openSettingsFromRemote() {}
}
