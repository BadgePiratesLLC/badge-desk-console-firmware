# Headless simulator (Nexus 3844dcbc)

Renders the TV Room remote and the Settings "Home screen" pages to PNG with the
same source files the firmware compiles, no hardware and no window.

    pio run -e desk_console        # once, so .pio/libdeps/desk_console/lvgl exists
    cd sim
    make screenshots               # TV Room remote states -> out/*.png
    make settings_screenshots      # Settings > Display row and the Home screen picker

Real: `RoomRemoteView.cpp`, `RoomRemoteCore.cpp`, `HomeScreenPickerView.cpp`,
`CardApp.cpp` (Settings), the firmware `lv_conf.h` (16-bit colour) and the LVGL
PlatformIO resolved. Stand-ins (`sim/stubs`): Arduino String/millis, the LCD
palette header, and the network/NVS modules `CardApp` touches. This proves layout,
text fit and colours. It does not prove touch, Wi-Fi, Home Assistant or NVS; those
need the spare board.

To start clean, delete `build/`, `build_set/` and `out/` by hand.
Gotcha: the draw buffer must be aligned (`alignas(64)`) or LVGL can SIGBUS at -O1.
