#include "Layout.hpp"
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace azurerender::ui_editor {

const std::array<Anchor, 12>& anchors() {
    using A = Align;
    static const std::array<Anchor, 12> values{{
        {"top-left", {A::Start, A::Start}}, {"top", {A::Center, A::Start}}, {"top-right", {A::End, A::Start}},
        {"left", {A::Start, A::Center}}, {"center", {A::Center, A::Center}}, {"right", {A::End, A::Center}},
        {"bottom-left", {A::Start, A::End}}, {"bottom", {A::Center, A::End}}, {"bottom-right", {A::End, A::End}},
        {"stretch-x", {A::Stretch, A::Start}}, {"stretch-y", {A::Start, A::Stretch}},
        {"stretch", {A::Stretch, A::Stretch}}
    }};
    return values;
}

const Anchor& anchor(const std::string& name) {
    for (const auto& preset : anchors()) if (name == preset.name) return preset;
    return anchors().front();
}

bool usable(const Rect& box) {
    return box[2] > 0 && box[3] > 0 && std::all_of(box.begin(), box.end(), [](float v) {
        return std::isfinite(v) && std::abs(v) < 1000000.f;
    });
}

bool contains(const Rect& r, Point p) {
    return p[0] >= r[0] && p[1] >= r[1] && p[0] < r[0] + r[2] && p[1] < r[1] + r[3];
}

Point grip(const Rect& r, int handle) {
    return {r[0] + r[2] * (handle & left ? 0.f : handle & right ? 1.f : .5f),
            r[1] + r[3] * (handle & top ? 0.f : handle & bottom ? 1.f : .5f)};
}

Rect aligned(const Measurement& box, const Anchor& preset) {
    auto result = box.border;
    for (int axis = 0; axis < 2; ++axis) {
        const auto mode = preset.axis[axis];
        if (preset.axis[1 - axis] == Align::Stretch && mode != Align::Stretch) continue;
        const auto extent = box.containing[axis + 2];
        if (mode == Align::Stretch) result[axis + 2] = extent;
        const auto free = extent - result[axis + 2];
        result[axis] = box.containing[axis] + (mode == Align::Center ? free * .5f : mode == Align::End ? free : 0.f);
    }
    return result;
}

std::string pixels(float value) {
    if (!std::isfinite(value) || std::abs(value) > 1000000.f) throw std::invalid_argument("Invalid UI length");
    auto result = std::to_string(std::round(value * 100.f) / 100.f);
    while (result.back() == '0') result.pop_back();
    if (result.back() == '.') result.pop_back();
    return (result == "-0" ? "0" : result) + "px";
}

// RCSS absolute offsets use the containing padding box. Center anchors use
// 50% plus an explicit margin, which keeps the offset in design pixels.
Change geometry(const Measurement& box, Rect target, const Anchor& preset, const Anchor& previous) {
    if (!usable(target) || !usable(box.containing)) throw std::invalid_argument("Invalid UI rectangle");
    Change result;
    result.attributes["data-ui-anchor"] = preset.name;
    auto& style = result.styles;
    style["position"] = "absolute";
    style["box-sizing"] = "border-box";
    for (int i = 0; i < 2; ++i) {
        const auto mode = preset.axis[i];
        const auto offset = target[i] - box.containing[i];
        const auto parent = box.containing[i + 2];
        const auto size = target[i + 2];
        const auto nearEdge = i ? "top" : "left";
        const auto farEdge = i ? "bottom" : "right";
        const auto margin = i ? "margin-top" : "margin-left";
        float lead = box.margins[i];
        if (previous.axis[i] == Align::Center && mode != Align::Center) {
            style[margin] = "0px";
            lead = 0;
        }
        style[nearEdge] = mode == Align::End ? "auto" : mode == Align::Center ? "50%" : pixels(offset - lead);
        style[farEdge] = mode == Align::End || mode == Align::Stretch
            ? pixels(parent - offset - size - box.margins[i + 2]) : "auto";
        style[i ? "height" : "width"] = mode == Align::Stretch ? "auto" : pixels(size);
        if (mode == Align::Center) style[margin] = pixels(offset - parent * .5f);
    }
    return result;
}

Rect adjust(Rect original, int handle, Point delta, const std::vector<Rect>& targets, float threshold, Guides& guides) {
    guides = {};
    auto result = original;
    for (int i = 0; i < 2; ++i) {
        const int edge = (handle >> (2 * i)) & 3;
        if (handle && edge == 0) continue;
        float low = original[i], high = low + original[i + 2];
        const auto shift = std::round(delta[i]);
        if (edge != 2) low += shift;
        if (edge != 1) high += shift;
        if (edge == 1) low = std::min(low, high - 1);
        if (edge == 2) high = std::max(high, low + 1);
        float best = threshold, correction = 0;
        for (const auto& target : targets) {
            for (const float ratio : {0.f, 1.f, .5f}) {
                const float line = target[i] + ratio * target[i + 2];
                const auto compare = [&](float from) {
                    const float d = line - from;
                    if (std::abs(d) >= best || (edge == 1 && low + d >= high) ||
                        (edge == 2 && high + d <= low)) return;
                    best = std::abs(d);
                    correction = d;
                    (i ? guides.y : guides.x) = line;
                };
                if (edge != 2) compare(low);
                if (edge != 1) compare(high);
                if (edge == 0) compare((low + high) * .5f);
            }
        }
        if (edge != 2) low += correction;
        if (edge != 1) high += correction;
        result[i] = low;
        result[i + 2] = high - low;
    }
    return result;
}
} // namespace azurerender::ui_editor
