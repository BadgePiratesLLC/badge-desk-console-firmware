#pragma once
#include <cstdint>
// Writes a WxH RGB565 (little-endian, as LVGL's 16-bit depth lays it out) buffer as an RGB PNG.
bool sim_write_png565(const char* path, const uint8_t* rgb565, int w, int h);
