// What the Tile inspector panel shows: which tile, or tiles, the console draws at a point of the
// screen, with their artwork and palette (docs/cobble.md section 3).
#pragma once

#include <array>
#include <cstdint>
#include <vector>

#include "machine.h"

struct TileInspection {
    enum class Layer { Background, Sprite };
    // Why a layer does not decide the colour of the pixel, if it doesn't.
    enum class Hidden {
        No,                // this layer's colour is the one on screen
        Transparent,       // a sprite pixel of colour 0
        BehindBackground,  // a sprite marked behind, over a background pixel that is not colour 0
        CoveredBySprite,   // a sprite with a lower number has a colour here
        CoveredBySprites   // background under a sprite pixel
    };

    struct Hit {
        Layer layer = Layer::Background;
        int tile = 0;            // tile number 0-255
        uint16_t tileAddr = 0;   // where the tile's 32 bytes start in tile RAM
        int px = 0, py = 0;      // the pixel as stored in tile RAM, row py and column px; a flipped sprite is read from the other side
        uint8_t colour = 0;      // palette index of that pixel
        Hidden hidden = Hidden::No;
        int left = 0, top = 0;   // screen position of the tile's top-left pixel; may be off the screen
        // Background:
        int column = 0, row = 0;  // in the 32x32 tile map
        uint16_t mapAddr = 0;     // the map entry that chose the tile
        // Sprite:
        int sprite = 0;           // number 0-63
        bool flipX = false, flipY = false, behind = false;
    };

    int x = 0, y = 0;             // the screen pixel looked at
    bool backgroundOn = true;
    bool spritesOn = true;      // sprites are being drawn: enabled in VCTRL and not hidden by the viewer
    bool spritesHidden = false;  // the viewer's "hide sprites" is on (Machine::setSpritesHidden)
    // Every layer that covers the pixel with a tile, in the order the console stacks them: sprites by
    // number (a transparent one included), then the background (if it is on).
    std::vector<Hit> hits;
    int shown = -1;  // index in `hits` of the layer whose colour is on screen; -1: none (background off)
    uint8_t colour = 0;  // palette index on screen at the pixel
};

// Looks at the screen pixel (x, y), 0 <= x < 192, 0 <= y < 128, in the console's current state: video
// memory, scroll and VCTRL as they are now, which is what the next frame will be drawn from. With
// the machine's sprites hidden, no sprite is listed, as in the picture.
TileInspection inspectPixel(const cobble::Machine& machine, int x, int y);

// The byte of tile RAM that holds the hit's pixel, and whether the pixel is its high nibble (the left
// pixel of the pair; docs/cobble.md section 3.3).
uint16_t pixelByteAddr(const TileInspection::Hit& hit);
bool pixelIsHighNibble(const TileInspection::Hit& hit);

// The 64 palette indices of tile `tile`, row by row, as stored (no flipping).
std::array<uint8_t, 64> tilePixels(const cobble::Machine& machine, int tile);

// The 16 palette entries as $0RGB.
std::array<uint16_t, 16> paletteEntries(const cobble::Machine& machine);

// Bit i set: the tile has a pixel of colour i.
uint16_t coloursUsed(const std::array<uint8_t, 64>& pixels);

const char* describeHidden(TileInspection::Hidden hidden);

// The link between the Tile inspector's kept pixel and the Memory panel's hex view, once the user has
// clicked the tile's address: the 32 bytes of the pixel's tile are marked in the hex view, and the byte
// holding the pixel. While it is linked the marks follow the kept pixel, so they never describe a tile
// the inspector is no longer showing.
class TileLink {
public:
    static constexpr int kTileBytes = 32;

    bool active() const { return active_; }
    uint16_t start() const { return start_; }     // first byte of the tile
    int tile() const { return (start_ - cobble::mem::kTiles) / kTileBytes; }
    uint16_t pixelByte() const { return pixelByte_; }
    // `addr` is in the marked tile, and the byte offset in it, or -1.
    int offsetOf(uint16_t addr) const { return active_ && addr >= start_ && addr < start_ + kTileBytes ? addr - start_ : -1; }

    // Links to the tile of `hit`. Always marks it; the view should be pointed at it too.
    void link(const TileInspection::Hit& hit);
    // Ends the link for good: the user chose somewhere else to look, or there is nothing to follow.
    void unlink() { active_ = suspended_ = false; }
    // Ends the link for now, remembering that it was there: the user has started typing an address and
    // may yet give up. Does nothing if not linked (or already suspended).
    void suspend();
    bool suspended() const { return suspended_; }
    // The user gave up typing: links to `kept` again (what is drawn at the kept pixel, null if nothing)
    // if the link was suspended, and returns true; the view should be pointed at it. Either way it is
    // no longer suspended. Anything that calls unlink() meanwhile (an address confirmed with Enter, a
    // variable chosen) makes this do nothing.
    bool resume(const TileInspection::Hit* kept);

    enum class Follow {
        Unchanged,  // not linked, or the same tile and pixel byte as before
        Marked,     // another pixel of the same tile: the marked byte moved, the view stays where it is
        Moved,      // another tile: the view should be pointed at it (start())
        Unlinked    // nothing is kept, or nothing is drawn at the kept pixel: the marks are gone
    };
    // Called with what is drawn at the kept pixel (null: no pixel kept, or nothing drawn there).
    Follow follow(const TileInspection::Hit* kept);

private:
    bool active_ = false;
    bool suspended_ = false;
    uint16_t start_ = 0;
    uint16_t pixelByte_ = 0;
};
