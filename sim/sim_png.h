#pragma once
#include <cstdint>
#include <cstddef>

// Writes a WxH buffer of lv_color32_t (B,G,R,A byte order, see
// vendor/lvgl/src/misc/lv_color.h) out as an 8-bit RGB PNG, dropping alpha
// (the sim's root object is always fully opaque). Returns true on success.
bool sim_write_png(const char* path, const uint8_t* bgra, int w, int h);
