// The Tile inspector's data: which tile the console draws at a screen pixel, and its artwork and palette.
#include "helpers.h"
#include "tile_inspector.h"

namespace {

using cobble::Machine;
namespace mem = cobble::mem;
using Layer = TileInspection::Layer;
using Hidden = TileInspection::Hidden;

std::unique_ptr<Machine> blankMachine() { return test::machineFromAsm("        HALT\n"); }

// Tile `n`: every pixel has colour `fill`, except the top-left pixel, which has colour `corner`.
void setTile(Machine& m, int n, int fill, int corner) {
    for (int i = 0; i < 32; ++i) m.write(uint16_t(mem::kTiles + 32 * n + i), uint8_t(fill << 4 | fill));
    m.write(uint16_t(mem::kTiles + 32 * n), uint8_t(corner << 4 | fill));
}

void setMap(Machine& m, int column, int row, int tile) { m.write(uint16_t(mem::kMap + 32 * row + column), uint8_t(tile)); }

void setSprite(Machine& m, int n, int x, int y, int tile, int attr) {
    const uint16_t a = uint16_t(mem::kSprites + 4 * n);
    m.write(a, uint8_t(y + 8));
    m.write(uint16_t(a + 1), uint8_t(x + 8));
    m.write(uint16_t(a + 2), uint8_t(tile));
    m.write(uint16_t(a + 3), uint8_t(attr));
}

}  // namespace

TEST_CASE("a background pixel names the map entry, tile and pixel behind it") {
    auto m = blankMachine();
    setTile(*m, 9, 5, 12);
    setMap(*m, 3, 2, 9);
    const TileInspection t = inspectPixel(*m, 3 * 8 + 4, 2 * 8 + 6);
    REQUIRE(t.hits.size() == 1);
    CHECK(t.shown == 0);
    const auto& h = t.hits[0];
    CHECK(h.layer == Layer::Background);
    CHECK(h.tile == 9);
    CHECK(h.column == 3);
    CHECK(h.row == 2);
    CHECK(h.mapAddr == mem::kMap + 32 * 2 + 3);
    CHECK(h.tileAddr == mem::kTiles + 32 * 9);
    CHECK((h.px == 4 && h.py == 6));
    CHECK((h.left == 24 && h.top == 16));
    CHECK(t.colour == 5);
    CHECK(inspectPixel(*m, 24, 16).colour == 12);
}

TEST_CASE("scrolling moves the tile found under a pixel, and wraps around the 256 pixel map") {
    auto m = blankMachine();
    setTile(*m, 1, 3, 3);
    setTile(*m, 2, 7, 7);
    setMap(*m, 1, 0, 1);
    setMap(*m, 31, 31, 2);
    m->write(cobble::io::kScx, 8 + 3);
    const TileInspection a = inspectPixel(*m, 0, 0);  // map column 1, pixel 3 of the tile
    CHECK(a.hits[0].column == 1);
    CHECK(a.hits[0].tile == 1);
    CHECK(a.hits[0].px == 3);
    CHECK(a.hits[0].left == -3);  // the tile starts left of the screen

    m->write(cobble::io::kScx, 0);
    m->write(cobble::io::kScy, 250);
    const TileInspection b = inspectPixel(*m, 255 - 255 + 5, 5);  // 5 + 250 = 255: the last row of the map
    CHECK(b.hits[0].row == 31);
    CHECK(b.hits[0].py == 7);
    const TileInspection c = inspectPixel(*m, 5, 6);  // wraps to row 0
    CHECK(c.hits[0].row == 0);
}

TEST_CASE("a sprite over the background is the tile shown, and the background is listed under it") {
    auto m = blankMachine();
    setTile(*m, 4, 2, 2);
    setTile(*m, 20, 9, 14);
    setMap(*m, 5, 5, 4);
    setSprite(*m, 7, 40, 40, 20, 0);
    const TileInspection t = inspectPixel(*m, 43, 42);
    REQUIRE(t.hits.size() == 2);
    CHECK(t.shown == 0);
    CHECK(t.hits[0].layer == Layer::Sprite);
    CHECK(t.hits[0].sprite == 7);
    CHECK(t.hits[0].tile == 20);
    CHECK((t.hits[0].px == 3 && t.hits[0].py == 2));
    CHECK((t.hits[0].left == 40 && t.hits[0].top == 40));
    CHECK(t.colour == 9);
    CHECK(t.hits[1].layer == Layer::Background);
    CHECK(t.hits[1].tile == 4);
    CHECK(t.hits[1].hidden == Hidden::CoveredBySprites);
    CHECK(t.hits[0].hidden == Hidden::No);
}

TEST_CASE("sprite flips choose the artwork pixel under the screen pixel") {
    auto m = blankMachine();
    setTile(*m, 3, 5, 12);  // colour 12 at the top-left pixel only
    setSprite(*m, 0, 20, 20, 3, 1);                // flipped horizontally
    setSprite(*m, 1, 60, 20, 3, 2);                // vertically
    setSprite(*m, 2, 100, 20, 3, 3);               // both
    const TileInspection h = inspectPixel(*m, 27, 20);
    CHECK((h.hits[0].px == 0 && h.hits[0].py == 0));
    CHECK(h.hits[0].flipX);
    CHECK(h.colour == 12);
    const TileInspection v = inspectPixel(*m, 60, 27);
    CHECK((v.hits[0].px == 0 && v.hits[0].py == 0));
    CHECK(v.colour == 12);
    const TileInspection hv = inspectPixel(*m, 107, 27);
    CHECK((hv.hits[0].px == 0 && hv.hits[0].py == 0));
    CHECK(hv.hits[0].flipX);
    CHECK(hv.hits[0].flipY);
    CHECK(inspectPixel(*m, 100, 20).hits[0].px == 7);
}

TEST_CASE("sprites that do not decide the pixel say why") {
    auto m = blankMachine();
    setTile(*m, 1, 6, 0);   // opaque, with a transparent top-left pixel
    setTile(*m, 2, 8, 8);
    setMap(*m, 0, 0, 2);    // an opaque background
    setSprite(*m, 0, 0, 0, 1, 0);        // transparent at its top-left
    setSprite(*m, 1, 0, 0, 1, 4);        // behind the background
    setSprite(*m, 2, 0, 0, 1, 0);        // opaque only away from the corner
    setSprite(*m, 3, 0, 0, 1, 0);

    const TileInspection corner = inspectPixel(*m, 0, 0);
    REQUIRE(corner.hits.size() == 5);
    CHECK(corner.hits[0].hidden == Hidden::Transparent);
    CHECK(corner.hits[1].hidden == Hidden::Transparent);
    CHECK(corner.hits[4].layer == Layer::Background);
    CHECK(corner.hits[4].hidden == Hidden::No);
    CHECK(corner.shown == 4);
    CHECK(corner.colour == 8);

    const TileInspection inside = inspectPixel(*m, 3, 3);
    REQUIRE(inside.hits.size() == 5);
    CHECK(inside.hits[0].hidden == Hidden::No);
    CHECK(inside.shown == 0);
    CHECK(inside.hits[1].hidden == Hidden::BehindBackground);
    CHECK(inside.hits[2].hidden == Hidden::CoveredBySprite);
    CHECK(inside.hits[4].hidden == Hidden::CoveredBySprites);
    CHECK(inside.colour == 6);
}

TEST_CASE("a behind sprite shows only where the background is colour 0") {
    auto m = blankMachine();
    setTile(*m, 1, 6, 6);
    setTile(*m, 2, 8, 0);
    setMap(*m, 0, 0, 2);
    setSprite(*m, 0, 0, 0, 1, 4);
    const TileInspection over = inspectPixel(*m, 4, 4);
    CHECK(over.hits[0].hidden == Hidden::BehindBackground);
    CHECK(over.hits[0].behind);
    CHECK(over.shown == 1);
    CHECK(over.colour == 8);
    setMap(*m, 0, 0, 0);  // tile 0 is empty: colour 0 everywhere
    const TileInspection clear = inspectPixel(*m, 4, 4);
    CHECK(clear.hits[0].hidden == Hidden::No);
    CHECK(clear.shown == 0);
    CHECK(clear.colour == 6);
}

TEST_CASE("VCTRL switches the layers off in the inspector as on screen") {
    auto m = blankMachine();
    setTile(*m, 1, 6, 6);
    setTile(*m, 2, 8, 8);
    setMap(*m, 0, 0, 2);
    setSprite(*m, 0, 0, 0, 1, 0);

    m->write(cobble::io::kVctrl, 2);  // sprites only
    TileInspection t = inspectPixel(*m, 2, 2);
    REQUIRE(t.hits.size() == 1);
    CHECK(t.hits[0].layer == Layer::Sprite);
    CHECK(!t.backgroundOn);
    CHECK(t.colour == 6);
    t = inspectPixel(*m, 12, 12);  // nothing but the empty background
    CHECK(t.hits.empty());
    CHECK(t.shown == -1);
    CHECK(t.colour == 0);

    m->write(cobble::io::kVctrl, 1);  // background only
    t = inspectPixel(*m, 2, 2);
    REQUIRE(t.hits.size() == 1);
    CHECK(t.hits[0].layer == Layer::Background);
    CHECK(!t.spritesOn);
    CHECK(t.colour == 8);
}

TEST_CASE("the inspector agrees with the picture the console draws") {
    auto m = blankMachine();
    for (int i = 1; i < 6; ++i) {
        setTile(*m, i, i + 1, 0);
        m->write(uint16_t(mem::kTiles + 32 * i + 5), uint8_t(i << 4 | (i + 7)));
    }
    for (int cy = 0; cy < 16; ++cy)
        for (int cx = 0; cx < 24; ++cx) setMap(*m, cx, cy, (cx + cy) % 6);
    setSprite(*m, 0, 10, 10, 1, 0);
    setSprite(*m, 1, 12, 14, 2, 3);
    setSprite(*m, 2, 11, 12, 3, 4);
    setSprite(*m, 3, 188, 124, 4, 1);
    setSprite(*m, 4, 0, 0, 5, 2);
    m->write(cobble::io::kScx, 13);
    m->write(cobble::io::kScy, 5);
    for (int i = 0; i < 16; ++i) m->write(uint16_t(mem::kPalette + 2 * i), uint8_t(i * 16 + 15 - i));
    m->runFrame();
    m->runFrame();  // line 0 of the first frame is drawn before it starts
    const auto palette = paletteEntries(*m);
    int sprites = 0;
    for (int y = 0; y < cobble::kScreenHeight; ++y) {
        for (int x = 0; x < cobble::kScreenWidth; ++x) {
            const TileInspection t = inspectPixel(*m, x, y);
            if (t.shown >= 0 && t.hits[size_t(t.shown)].layer == Layer::Sprite) ++sprites;
            const uint32_t want = m->frame()[size_t(y * cobble::kScreenWidth + x)];
            if (cobble::paletteToArgb(palette[t.colour]) != want) FAIL("pixel " << x << "," << y << " colour " << int(t.colour) << " got " << " frame " << want << " want " << cobble::paletteToArgb(palette[t.colour]));
        }
    }
    CHECK(sprites > 0);
}

TEST_CASE("tile artwork and palette are read from video memory") {
    auto m = blankMachine();
    setTile(*m, 77, 3, 15);
    const auto px = tilePixels(*m, 77);
    CHECK(px[0] == 15);
    CHECK(px[1] == 3);
    CHECK(px[63] == 3);
    CHECK(coloursUsed(px) == ((1u << 15) | (1u << 3)));

    m->write(mem::kPalette + 2 * 6, 0xA5);
    m->write(mem::kPalette + 2 * 6 + 1, 0x0C);
    const auto pal = paletteEntries(*m);
    CHECK(pal[6] == 0x0CA5);
    CHECK(pal[0] == cobble::kDefaultPalette[0]);
}

TEST_CASE("hiding sprites changes the picture and the inspector, and nothing the game can see") {
    auto m = test::machineFromAsm("        LD r0, [$FF05]\n        ST [$A000], r0\n        HALT\n");
    setTile(*m, 1, 6, 6);
    setTile(*m, 2, 8, 8);
    setMap(*m, 0, 0, 2);
    setSprite(*m, 0, 0, 0, 1, 0);
    m->runFrame();
    m->runFrame();
    const uint32_t spriteColour = test::paletteColour(6), bgColour = test::paletteColour(8);
    CHECK(m->frame()[size_t(2 * cobble::kScreenWidth + 2)] == spriteColour);

    std::vector<uint8_t> before;
    for (uint32_t a = mem::kRamStart; a < 0x10000; ++a) before.push_back(m->peek(uint16_t(a)));

    m->setSpritesHidden(true);
    CHECK(m->spritesHidden());
    m->redrawFrame();
    CHECK(m->frame()[size_t(2 * cobble::kScreenWidth + 2)] == bgColour);
    const TileInspection t = inspectPixel(*m, 2, 2);
    REQUIRE(t.hits.size() == 1);
    CHECK(t.hits[0].layer == Layer::Background);
    CHECK(t.spritesHidden);
    CHECK(t.colour == 8);

    std::vector<uint8_t> after;
    for (uint32_t a = mem::kRamStart; a < 0x10000; ++a) after.push_back(m->peek(uint16_t(a)));
    CHECK(before == after);  // tile RAM, map, sprite table, palette, work RAM and the registers, VCTRL included

    // The game still reads VCTRL as it set it, and a new frame is drawn without sprites.
    m->reset();
    CHECK(m->spritesHidden());
    m->write(cobble::io::kVctrl, 3);
    CHECK(m->read(cobble::io::kVctrl) == 3);

    m->setSpritesHidden(false);
    m->redrawFrame();
    CHECK(m->frame()[size_t(2 * cobble::kScreenWidth + 2)] == test::paletteColour(0));  // reset cleared tiles, map and sprites
    setTile(*m, 1, 6, 6);
    setSprite(*m, 0, 0, 0, 1, 0);
    m->redrawFrame();
    CHECK(m->frame()[size_t(2 * cobble::kScreenWidth + 2)] == spriteColour);
    CHECK(!inspectPixel(*m, 2, 2).spritesHidden);
}

TEST_CASE("the byte and nibble of a pixel hold its colour, flipped sprites included") {
    auto m = blankMachine();
    // Tile 6: every pixel a different colour, so a wrong byte or nibble shows.
    for (int i = 0; i < 32; ++i) m->write(uint16_t(mem::kTiles + 32 * 6 + i), uint8_t(((2 * i) & 15) << 4 | ((2 * i + 1 + i / 4) & 15)));
    setMap(*m, 2, 2, 6);
    setSprite(*m, 0, 40, 40, 6, 0);
    setSprite(*m, 1, 60, 40, 6, 1);
    setSprite(*m, 2, 80, 40, 6, 2);
    setSprite(*m, 3, 100, 40, 6, 3);
    int checked = 0;
    auto check = [&](int x, int y) {
        const TileInspection t = inspectPixel(*m, x, y);
        REQUIRE(t.shown >= 0);
        const auto& h = t.hits[size_t(t.shown)];
        const uint8_t b = m->peek(pixelByteAddr(h));
        CHECK(pixelIsHighNibble(h) == ((h.px & 1) == 0));
        CHECK((pixelIsHighNibble(h) ? b >> 4 : b & 15) == h.colour);
        CHECK(pixelByteAddr(h) >= h.tileAddr);
        CHECK(pixelByteAddr(h) < h.tileAddr + 32);
        ++checked;
    };
    for (int dy = 0; dy < 8; ++dy)
        for (int dx = 0; dx < 8; ++dx) {
            for (int left : {40, 60, 80, 100}) check(left + dx, 40 + dy);
            check(16 + dx, 16 + dy);
        }
    CHECK(checked == 5 * 64);
}

namespace {

const TileInspection::Hit* shownHit(const TileInspection& t) { return t.shown >= 0 ? &t.hits[size_t(t.shown)] : nullptr; }

}  // namespace

TEST_CASE("the Memory link follows the kept pixel and lets go when nothing is kept") {
    auto m = blankMachine();
    setTile(*m, 3, 5, 5);
    setTile(*m, 4, 7, 7);
    setMap(*m, 0, 0, 3);
    setMap(*m, 1, 0, 4);
    const TileInspection a = inspectPixel(*m, 2, 3);    // tile 3
    const TileInspection same = inspectPixel(*m, 6, 6);  // tile 3, another pixel
    const TileInspection other = inspectPixel(*m, 10, 1);  // tile 4

    TileLink link;
    CHECK(!link.active());
    CHECK(link.follow(shownHit(other)) == TileLink::Follow::Unchanged);  // not linked: nothing happens
    CHECK(!link.active());

    link.link(*shownHit(a));
    CHECK(link.active());
    CHECK(link.tile() == 3);
    CHECK(link.start() == mem::kTiles + 32 * 3);
    CHECK(link.pixelByte() == pixelByteAddr(*shownHit(a)));
    CHECK(link.follow(shownHit(a)) == TileLink::Follow::Unchanged);

    CHECK(link.follow(shownHit(same)) == TileLink::Follow::Marked);
    CHECK(link.tile() == 3);
    CHECK(link.pixelByte() == pixelByteAddr(*shownHit(same)));

    CHECK(link.follow(shownHit(other)) == TileLink::Follow::Moved);
    CHECK(link.tile() == 4);
    CHECK(link.pixelByte() == pixelByteAddr(*shownHit(other)));
    CHECK(link.offsetOf(link.start()) == 0);
    CHECK(link.offsetOf(uint16_t(link.start() + 31)) == 31);
    CHECK(link.offsetOf(uint16_t(link.start() + 32)) == -1);
    CHECK(link.offsetOf(uint16_t(link.start() - 1)) == -1);

    CHECK(link.follow(nullptr) == TileLink::Follow::Unlinked);
    CHECK(!link.active());
    CHECK(link.offsetOf(mem::kTiles + 32 * 4) == -1);
    CHECK(link.follow(shownHit(a)) == TileLink::Follow::Unchanged);  // a released link stays released
    CHECK(!link.active());

    link.link(*shownHit(a));
    link.unlink();  // what typing an address does
    CHECK(link.follow(shownHit(other)) == TileLink::Follow::Unchanged);
    CHECK(!link.active());
}

TEST_CASE("the link tracks a tile that changes under the kept pixel") {
    auto m = blankMachine();
    setTile(*m, 3, 5, 5);
    setTile(*m, 4, 7, 7);
    setMap(*m, 0, 0, 3);
    TileLink link;
    link.link(*shownHit(inspectPixel(*m, 2, 2)));
    setMap(*m, 0, 0, 4);  // the game draws another tile there
    CHECK(link.follow(shownHit(inspectPixel(*m, 2, 2))) == TileLink::Follow::Moved);
    CHECK(link.tile() == 4);
}

TEST_CASE("giving up typing an address resumes the link; confirming one or choosing a variable does not") {
    auto m = blankMachine();
    setTile(*m, 3, 5, 5);
    setTile(*m, 4, 7, 7);
    setMap(*m, 0, 0, 3);
    setMap(*m, 1, 0, 4);
    const TileInspection a = inspectPixel(*m, 2, 3);
    const TileInspection b = inspectPixel(*m, 10, 1);

    TileLink link;
    link.suspend();  // not linked: nothing to remember
    CHECK(!link.suspended());
    CHECK(!link.resume(shownHit(a)));

    link.link(*shownHit(a));
    link.suspend();  // the first typed character
    CHECK(!link.active());
    CHECK(link.suspended());
    CHECK(link.follow(shownHit(b)) == TileLink::Follow::Unchanged);  // no following while typing
    link.suspend();  // more typing changes nothing
    CHECK(link.suspended());
    CHECK(link.resume(shownHit(b)));  // Escape: back on the tile of the pixel that is kept now
    CHECK(link.active());
    CHECK(!link.suspended());
    CHECK(link.tile() == 4);
    CHECK(link.pixelByte() == pixelByteAddr(*shownHit(b)));

    link.suspend();
    link.unlink();  // an address confirmed with Enter, or a variable chosen
    CHECK(!link.suspended());
    CHECK(!link.resume(shownHit(a)));
    CHECK(!link.active());

    link.link(*shownHit(a));
    link.suspend();
    CHECK(!link.resume(nullptr));  // the pixel was released meanwhile: nothing to go back to
    CHECK(!link.active());
    CHECK(!link.suspended());
    CHECK(!link.resume(shownHit(a)));  // and Escape does not do it twice
}
