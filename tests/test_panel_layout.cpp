// Placing newly opened panels so they do not cover the ones already open.
#include <doctest/doctest.h>

#include "panel_layout.h"

namespace {

const PanelRect kArea{0, 20, 800, 500};  // below a menu bar, above a status bar

bool overlaps(PanelPos p, float w, float h, const PanelRect& o) {
    return p.x < o.x + o.w && o.x < p.x + w && p.y < o.y + o.h && o.y < p.y + h;
}

bool inside(PanelPos p, float w, float h) {
    return p.x >= kArea.x && p.y >= kArea.y && p.x + w <= kArea.x + kArea.w && p.y + h <= kArea.y + kArea.h;
}

}  // namespace

TEST_CASE("a panel that covers nothing stays where it is") {
    const PanelPos p = placePanel(kArea, 200, 100, {300, 200}, {{0, 20, 100, 100}});
    CHECK(p.x == 300);
    CHECK(p.y == 200);
}

TEST_CASE("a panel opening exactly on top of another moves beside it") {
    const PanelRect cartridgeInfo{60, 60, 420, 120};
    const PanelPos p = placePanel(kArea, 380, 220, {60, 60}, {cartridgeInfo});
    CHECK(inside(p, 380, 220));
    CHECK_FALSE(overlaps(p, 380, 220, cartridgeInfo));
}

TEST_CASE("the first free corner is used") {
    const PanelRect topLeft{0, 20, 300, 200};
    const PanelPos p = placePanel(kArea, 200, 100, {0, 20}, {topLeft});
    CHECK_FALSE(overlaps(p, 200, 100, topLeft));
    CHECK(inside(p, 200, 100));
}

TEST_CASE("three open panels: the fourth finds the free space") {
    const std::vector<PanelRect> open = {{430, 20, 370, 450}, {0, 280, 420, 240}, {0, 20, 420, 110}};
    const PanelPos p = placePanel(kArea, 400, 140, {60, 60}, open);
    CHECK(inside(p, 400, 140));
    for (const PanelRect& o : open) CHECK_FALSE(overlaps(p, 400, 140, o));
}

TEST_CASE("when nothing is free, the least covered spot wins, not the requested one") {
    const std::vector<PanelRect> open = {{0, 20, 800, 400}};  // leaves a 100-high strip at the bottom
    const PanelPos p = placePanel(kArea, 300, 150, {100, 100}, open);
    CHECK(inside(p, 300, 150));
    CHECK(p.y == doctest::Approx(370));  // as low as possible: only 50 of its 150 rows covered
}

TEST_CASE("a panel off the edge of the window is brought back inside") {
    const PanelPos p = placePanel(kArea, 200, 100, {750, 480}, {});
    CHECK(inside(p, 200, 100));
}

TEST_CASE("a panel bigger than the window goes to its top-left") {
    const PanelPos p = placePanel(kArea, 900, 600, {50, 50}, {});
    CHECK(p.x == 0);
    CHECK(p.y == 20);
}

TEST_CASE("panels stack in a column against the right edge, left-aligned to the widest") {
    const PanelColumn c = stackPanelColumn(1000, 30, 10, {{0, 0, 400, 600}, {0, 0, 300, 200}});
    CHECK(c.width == 400);
    REQUIRE(c.pos.size() == 2);
    CHECK(c.pos[0].x == 590);  // 1000 - 10 - 400
    CHECK(c.pos[0].y == 30);
    CHECK(c.pos[1].x == 590);
    CHECK(c.pos[1].y == 640);  // below the first, with a gap
    CHECK(c.bottom == 850);
}

TEST_CASE("a panel that has not been measured yet takes no room in the column") {
    const PanelColumn c = stackPanelColumn(1000, 30, 10, {{0, 0, 0, 0}, {0, 0, 400, 100}});
    CHECK(c.pos[0].y == 30);
    CHECK(c.pos[1].y == 30);
    CHECK(c.bottom == 140);
    CHECK(stackPanelColumn(1000, 30, 10, {}).bottom == 30);
}

TEST_CASE("the window grows to show the picture and the panels, and never shrinks") {
    const WindowSize big = growWindowToFit({768, 560}, {1920, 1080}, 1130, 650);
    CHECK(big.w == 1130);
    CHECK(big.h == 650);
    const WindowSize same = growWindowToFit({1400, 900}, {1920, 1080}, 1130, 650);
    CHECK(same.w == 1400);
    CHECK(same.h == 900);
    const WindowSize mixed = growWindowToFit({1400, 560}, {1920, 1080}, 1130, 650);
    CHECK(mixed.w == 1400);
    CHECK(mixed.h == 650);
}

TEST_CASE("the window does not grow past the screen") {
    const WindowSize s = growWindowToFit({768, 560}, {1280, 720}, 2000, 3000);
    CHECK(s.w == 1280);
    CHECK(s.h == 720);
    const WindowSize already = growWindowToFit({1500, 800}, {1280, 720}, 2000, 3000);
    CHECK(already.w == 1500);
    CHECK(already.h == 800);
}
