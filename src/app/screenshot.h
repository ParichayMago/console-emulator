// Saving the console's screen as a PNG file.
#pragma once

#include <cstdint>
#include <ctime>
#include <functional>
#include <string>
#include <vector>

// Path for a new screenshot next to the cartridge: "<folder>/<cartridge name>-YYYY-MM-DD-HHMMSS.png",
// using local time. If that file already exists, "-2", "-3", ... is added before ".png".
std::string nextScreenshotPath(const std::string& cartPath, std::time_t when);

// Path for a new picture of the tiles: "<folder>/<cartridge name>-tiles-YYYY-MM-DD-HHMMSS.png",
// numbered like the screenshots when it exists. A new file every time, so edited art is never overwritten.
std::string nextTilesPath(const std::string& cartPath, std::time_t when);

// "<folder>/<cartridge name><label>-YYYY-MM-DD-HHMMSS<extension>" in the cartridge's folder, numbered
// like the screenshots when it exists. The other nextXxxPath functions, and the WAV recordings, use it.
std::string nextSiblingPath(const std::string& cartPath, const std::string& label, const std::string& extension,
                            std::time_t when);

constexpr int kTileSheetWidth = 128;   // 16 tiles of 8 pixels
constexpr int kTileSheetHeight = 128;  // 16 rows of tiles

// The 256 tiles of tile RAM ($C000-$DFFF, docs/cobble.md section 3.3) as one picture, tile 0 at the top
// left and 16 tiles to a row, as 0xAARRGGBB. Each pixel takes the colour its palette index has in the
// console's *default* palette, whatever palette the game has set: that is the palette the assembler's
// .incpng reads, so the picture assembles back to the same tiles. `peek` reads a byte of memory.
std::vector<uint32_t> tileSheet(const std::function<uint8_t(uint16_t)>& peek);

// Writes width x height pixels (0xAARRGGBB, row by row) as an RGB PNG. On failure returns false and
// sets error.
bool writePng(const std::string& path, const uint32_t* argb, int width, int height, std::string& error);
