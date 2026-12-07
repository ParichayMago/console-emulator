#include "png_tiles.h"

#include <cstdio>

#define STB_IMAGE_STATIC
#define STBI_ONLY_PNG
#define STB_IMAGE_IMPLEMENTATION
#include "stb_image.h"

#include "machine.h"

namespace cobble {

namespace {

struct Rgb {
    int r, g, b;
};

Rgb paletteRgb(int index) {
    const uint32_t argb = paletteToArgb(kDefaultPalette[size_t(index)]);
    return {int((argb >> 16) & 0xFF), int((argb >> 8) & 0xFF), int(argb & 0xFF)};
}

std::string hexColour(const Rgb& c) {
    char buf[16];
    std::snprintf(buf, sizeof buf, "#%02X%02X%02X", c.r, c.g, c.b);
    return buf;
}

}  // namespace

PngTiles tilesFromPng(const std::string& contents) {
    PngTiles out;
    int width = 0, height = 0, channels = 0;
    unsigned char* pixels =
        stbi_load_from_memory(reinterpret_cast<const unsigned char*>(contents.data()), int(contents.size()), &width,
                              &height, &channels, 4);
    if (!pixels) {
        out.error = std::string("cannot read the picture as a PNG file (") + stbi_failure_reason() + ")";
        return out;
    }
    struct Free {
        unsigned char* p;
        ~Free() { stbi_image_free(p); }
    } freePixels{pixels};

    if (width % 8 != 0 || height % 8 != 0) {
        out.error = "the picture is " + std::to_string(width) + "x" + std::to_string(height) +
                    " pixels; both sizes must be multiples of 8 to cut it into 8x8 tiles";
        return out;
    }

    const int tilesAcross = width / 8;
    out.bytes.assign(size_t(width) * size_t(height) / 2, 0);
    int bad = 0;
    std::string first;
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            const unsigned char* p = pixels + (size_t(y) * size_t(width) + size_t(x)) * 4;
            const Rgb c{p[0], p[1], p[2]};
            const int alpha = p[3];
            int index = -1;
            if (alpha == 0) {
                index = 0;
            } else if (alpha == 255) {
                for (int i = 0; i < 16 && index < 0; ++i) {
                    const Rgb q = paletteRgb(i);
                    if (q.r == c.r && q.g == c.g && q.b == c.b) index = i;
                }
            }
            if (index < 0) {
                if (++bad == 1) {
                    const int tile = (y / 8) * tilesAcross + x / 8;
                    const std::string where =
                        "pixel (" + std::to_string(x) + ", " + std::to_string(y) + ") in tile " + std::to_string(tile);
                    if (alpha != 255) {
                        first = where + " is partly transparent (alpha " + std::to_string(alpha) +
                                "); pixels must be fully opaque, or fully transparent for colour 0";
                    } else {
                        int best = 0;
                        long bestDistance = -1;
                        for (int i = 0; i < 16; ++i) {
                            const Rgb q = paletteRgb(i);
                            const long d = long(q.r - c.r) * (q.r - c.r) + long(q.g - c.g) * (q.g - c.g) +
                                           long(q.b - c.b) * (q.b - c.b);
                            if (bestDistance < 0 || d < bestDistance) {
                                bestDistance = d;
                                best = i;
                            }
                        }
                        first = where + " is " + hexColour(c) + ", which is not one of the console's 16 colours; the " +
                                "closest is " + hexColour(paletteRgb(best)) + " (colour " + std::to_string(best) + ")";
                    }
                }
                continue;
            }
            // Pixel (px, py) of tile t: row py of the tile is 4 bytes, the left pixel in the high nibble.
            const int tile = (y / 8) * tilesAcross + x / 8;
            const size_t byte = size_t(tile) * 32 + size_t(y % 8) * 4 + size_t(x % 8) / 2;
            out.bytes[byte] = uint8_t(out.bytes[byte] | (x % 2 == 0 ? index << 4 : index));
        }
    }
    if (bad > 0) {
        out.error = first;
        if (bad > 1) out.error += " (and " + std::to_string(bad - 1) + " more pixel" + (bad > 2 ? "s" : "") + " are wrong too)";
    }
    return out;
}

}  // namespace cobble
