// Where to open a panel so that it does not cover the panels already open.
#pragma once

#include <vector>

struct PanelRect {
    float x = 0, y = 0, w = 0, h = 0;
};

struct PanelPos {
    float x = 0, y = 0;
};

// Picks a top-left position for a panel of size w x h inside `area`, covering the `others` as little
// as possible. `current` (where the panel would open anyway, e.g. where the user last left it) is
// kept when it lies inside the area and covers nothing. Otherwise the corners of the area are tried
// first (top-left, top-right, bottom-left, bottom-right), then spots next to the other panels, then a
// grid over the area; the first with the least overlap wins. A panel larger than the area goes to
// its top-left.
PanelPos placePanel(const PanelRect& area, float w, float h, PanelPos current, const std::vector<PanelRect>& others);
