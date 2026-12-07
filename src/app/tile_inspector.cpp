#include "tile_inspector.h"

using cobble::Machine;
namespace mem = cobble::mem;

std::array<uint8_t, 64> tilePixels(const Machine& machine, int tile) {
    std::array<uint8_t, 64> out{};
    const uint16_t base = uint16_t(mem::kTiles + 32 * (tile & 255));
    for (int py = 0; py < 8; ++py) {
        for (int px = 0; px < 8; ++px) {
            const uint8_t b = machine.peek(uint16_t(base + py * 4 + (px >> 1)));
            out[size_t(py * 8 + px)] = (px & 1) ? (b & 15) : (b >> 4);
        }
    }
    return out;
}

std::array<uint16_t, 16> paletteEntries(const Machine& machine) {
    std::array<uint16_t, 16> out{};
    for (int i = 0; i < 16; ++i) {
        out[size_t(i)] = uint16_t(machine.peek(uint16_t(mem::kPalette + 2 * i)) |
                                  (machine.peek(uint16_t(mem::kPalette + 2 * i + 1)) << 8));
    }
    return out;
}

uint16_t pixelByteAddr(const TileInspection::Hit& hit) { return uint16_t(hit.tileAddr + hit.py * 4 + (hit.px >> 1)); }

bool pixelIsHighNibble(const TileInspection::Hit& hit) { return (hit.px & 1) == 0; }

uint16_t coloursUsed(const std::array<uint8_t, 64>& pixels) {
    uint16_t mask = 0;
    for (uint8_t p : pixels) mask = uint16_t(mask | (1u << (p & 15)));
    return mask;
}

TileInspection inspectPixel(const Machine& machine, int x, int y) {
    using Hit = TileInspection::Hit;
    using Hidden = TileInspection::Hidden;
    using Layer = TileInspection::Layer;

    TileInspection out;
    out.x = x;
    out.y = y;
    const uint8_t vctrl = machine.peek(cobble::io::kVctrl);
    out.backgroundOn = (vctrl & 1) != 0;
    out.spritesHidden = machine.spritesHidden();
    out.spritesOn = (vctrl & 2) != 0 && !out.spritesHidden;

    auto pixelOf = [&machine](int tile, int px, int py) -> uint8_t {
        const uint8_t b = machine.peek(uint16_t(mem::kTiles + 32 * tile + py * 4 + (px >> 1)));
        return (px & 1) ? (b & 15) : (b >> 4);
    };

    Hit bg;
    uint8_t bgColour = 0;
    if (out.backgroundOn) {
        const int scx = machine.peek(cobble::io::kScx), scy = machine.peek(cobble::io::kScy);
        const int vx = (x + scx) & 255, vy = (y + scy) & 255;
        bg.layer = Layer::Background;
        bg.column = vx >> 3;
        bg.row = vy >> 3;
        bg.mapAddr = uint16_t(mem::kMap + 32 * bg.row + bg.column);
        bg.tile = machine.peek(bg.mapAddr);
        bg.tileAddr = uint16_t(mem::kTiles + 32 * bg.tile);
        bg.px = vx & 7;
        bg.py = vy & 7;
        bg.colour = bgColour = pixelOf(bg.tile, bg.px, bg.py);
        bg.left = x - bg.px;
        bg.top = y - bg.py;
    }

    if (out.spritesOn) {
        for (int i = 0; i < 64; ++i) {
            const uint16_t a = uint16_t(mem::kSprites + 4 * i);
            const int top = int(machine.peek(a)) - 8, left = int(machine.peek(uint16_t(a + 1))) - 8;
            if (y < top || y >= top + 8 || x < left || x >= left + 8) continue;
            const uint8_t attr = machine.peek(uint16_t(a + 3));
            Hit h;
            h.layer = Layer::Sprite;
            h.sprite = i;
            h.tile = machine.peek(uint16_t(a + 2));
            h.tileAddr = uint16_t(mem::kTiles + 32 * h.tile);
            h.flipX = (attr & 1) != 0;
            h.flipY = (attr & 2) != 0;
            h.behind = (attr & 4) != 0;
            h.px = h.flipX ? 7 - (x - left) : x - left;
            h.py = h.flipY ? 7 - (y - top) : y - top;
            h.colour = pixelOf(h.tile, h.px, h.py);
            h.left = left;
            h.top = top;
            if (h.colour == 0) {
                h.hidden = Hidden::Transparent;
            } else if (h.behind && bgColour != 0) {
                h.hidden = Hidden::BehindBackground;
            } else if (out.shown >= 0) {
                h.hidden = Hidden::CoveredBySprite;
            } else {
                out.shown = int(out.hits.size());
            }
            out.hits.push_back(h);
        }
    }

    if (out.backgroundOn) {
        if (out.shown >= 0) bg.hidden = Hidden::CoveredBySprites;
        else out.shown = int(out.hits.size());
        out.hits.push_back(bg);
    }
    out.colour = out.shown >= 0 ? out.hits[size_t(out.shown)].colour : uint8_t(0);
    return out;
}

const char* describeHidden(TileInspection::Hidden hidden) {
    switch (hidden) {
        case TileInspection::Hidden::No: return "drawn";
        case TileInspection::Hidden::Transparent: return "transparent here (colour 0)";
        case TileInspection::Hidden::BehindBackground: return "behind the background here";
        case TileInspection::Hidden::CoveredBySprite: return "covered by a sprite with a lower number";
        case TileInspection::Hidden::CoveredBySprites: return "covered by a sprite";
    }
    return "";
}

void TileLink::suspend() {
    if (!active_) return;
    active_ = false;
    suspended_ = true;
}

bool TileLink::resume(const TileInspection::Hit* kept) {
    if (!suspended_) return false;
    suspended_ = false;
    if (!kept) return false;
    link(*kept);
    return true;
}

void TileLink::link(const TileInspection::Hit& hit) {
    active_ = true;
    suspended_ = false;
    start_ = hit.tileAddr;
    pixelByte_ = pixelByteAddr(hit);
}

TileLink::Follow TileLink::follow(const TileInspection::Hit* kept) {
    if (!active_) return Follow::Unchanged;
    if (!kept) {
        active_ = false;
        return Follow::Unlinked;
    }
    const bool sameTile = kept->tileAddr == start_;
    const uint16_t byte = pixelByteAddr(*kept);
    if (sameTile && byte == pixelByte_) return Follow::Unchanged;
    link(*kept);
    return sameTile ? Follow::Marked : Follow::Moved;
}
