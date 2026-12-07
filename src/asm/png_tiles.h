// Tile graphics from a PNG picture, for the .incpng directive.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace cobble {

struct PngTiles {
    // 32 bytes per tile in tile RAM format (docs/cobble.md, section 3.3), the picture's 8x8 tiles taken
    // left to right, top to bottom. Pixels that had a problem are 0, so the size is right even
    // when `error` is set. Empty when the picture could not be read or cut into tiles at all.
    std::vector<uint8_t> bytes;
    // What is wrong with the picture, empty if nothing. For colour problems it names the first
    // offending pixel and counts the others.
    std::string error;
};

// Reads PNG file contents. Every pixel must be fully transparent (colour 0) or exactly one of the
// console's 16 default palette colours, and the width and height must be multiples of 8.
PngTiles tilesFromPng(const std::string& fileContents);

}  // namespace cobble
