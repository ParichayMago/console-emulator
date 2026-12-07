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

// Panels stacked in a column against the right edge of a window `windowWidth` wide: the first from
// `top` down, each below the one before with `gap` between them, all starting at the left edge of
// the widest. `sizes` holds each panel's measured width and height (0 while not measured yet, which
// takes no room). The positions come back in the same order.
struct PanelColumn {
    std::vector<PanelPos> pos;
    float width = 0;   // of the widest panel
    float bottom = 0;  // below the last panel, plus `gap`
};
PanelColumn stackPanelColumn(float windowWidth, float top, float gap, const std::vector<PanelRect>& sizes);

// The window size that shows what is needed (`needW` x `needH`): the current size grown where it falls
// short, but not beyond `limit` (the screen) unless it is already larger. It never shrinks.
struct WindowSize {
    int w = 0, h = 0;
};
WindowSize growWindowToFit(WindowSize current, WindowSize limit, int needW, int needH);
