#include "panel_layout.h"

#include <algorithm>

namespace {

float overlap(const PanelRect& a, const PanelRect& b) {
    const float w = std::min(a.x + a.w, b.x + b.w) - std::max(a.x, b.x);
    const float h = std::min(a.y + a.h, b.y + b.h) - std::max(a.y, b.y);
    return (w > 0 && h > 0) ? w * h : 0.0f;
}

}  // namespace

PanelPos placePanel(const PanelRect& area, float w, float h, PanelPos current, const std::vector<PanelRect>& others) {
    const float maxX = std::max(area.x, area.x + area.w - w);
    const float maxY = std::max(area.y, area.y + area.h - h);
    auto clamp = [&](PanelPos p) { return PanelPos{std::clamp(p.x, area.x, maxX), std::clamp(p.y, area.y, maxY)}; };
    auto covered = [&](PanelPos p) {
        float total = 0;
        for (const PanelRect& o : others) total += overlap({p.x, p.y, w, h}, o);
        return total;
    };

    const PanelPos kept = clamp(current);
    if (kept.x == current.x && kept.y == current.y && covered(current) == 0) return current;

    std::vector<PanelPos> candidates = {
        {area.x, area.y}, {maxX, area.y}, {area.x, maxY}, {maxX, maxY},
    };
    for (const PanelRect& o : others) {
        candidates.push_back({o.x + o.w, o.y});  // right of it
        candidates.push_back({o.x - w, o.y});    // left of it
        candidates.push_back({o.x, o.y + o.h});  // below it
        candidates.push_back({o.x, o.y - h});    // above it
    }
    const int steps = 8;
    for (int gy = 0; gy <= steps; ++gy) {
        for (int gx = 0; gx <= steps; ++gx) {
            candidates.push_back({area.x + (maxX - area.x) * float(gx) / steps, area.y + (maxY - area.y) * float(gy) / steps});
        }
    }

    PanelPos best = kept;
    float bestCover = covered(kept);
    for (PanelPos c : candidates) {
        c = clamp(c);
        const float cover = covered(c);
        if (cover < bestCover) {
            best = c;
            bestCover = cover;
        }
    }
    return best;
}

PanelColumn stackPanelColumn(float windowWidth, float top, float gap, const std::vector<PanelRect>& sizes) {
    PanelColumn column;
    for (const PanelRect& r : sizes) column.width = std::max(column.width, r.w);
    const float left = windowWidth - gap - column.width;
    float y = top;
    for (const PanelRect& r : sizes) {
        column.pos.push_back({left, y});
        if (r.h > 0) y += r.h + gap;
    }
    column.bottom = y;
    return column;
}

WindowSize growWindowToFit(WindowSize current, WindowSize limit, int needW, int needH) {
    WindowSize size = current;
    size.w = std::max(current.w, std::min(needW, std::max(limit.w, current.w)));
    size.h = std::max(current.h, std::min(needH, std::max(limit.h, current.h)));
    return size;
}
