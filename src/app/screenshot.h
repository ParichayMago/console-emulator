// Saving the console's screen as a PNG file.
#pragma once

#include <cstdint>
#include <ctime>
#include <string>

// Path for a new screenshot next to the cartridge: "<folder>/<cartridge name>-YYYY-MM-DD-HHMMSS.png",
// using local time. If that file already exists, "-2", "-3", ... is added before ".png".
std::string nextScreenshotPath(const std::string& cartPath, std::time_t when);

// Writes width x height pixels (0xAARRGGBB, row by row) as an RGB PNG. On failure returns false and
// sets error.
bool writePng(const std::string& path, const uint32_t* argb, int width, int height, std::string& error);
