#pragma once
#include "../UiDocumentModel.hpp"
#include <array>
#include <vector>

namespace azurerender::ui_editor {

using Point = std::array<float, 2>;
using Rect = std::array<float, 4>; // x, y, width, height in design pixels.

struct Measurement {
    Rect border{}, containing{};
    Rect margins{}, padding{}; // left, top, right, bottom
    Fields computed;
    bool visible = false;
    std::string text;
    bool overflowX = false, overflowY = false, clipped = false, outside = false;
    bool issue() const { return outside || overflowX || overflowY; }
};

enum class Align { Start, Center, End, Stretch };
struct Anchor {
    const char* name;
    Align axis[2];
};

struct Guides {
    std::optional<float> x, y;
};
constexpr int left = 1, right = 2, top = 4, bottom = 8;
constexpr int handles[] = {left | top, top, right | top, right, right | bottom, bottom, left | bottom, left};

const std::array<Anchor, 12>& anchors();
const Anchor& anchor(const std::string& name);
Rect aligned(const Measurement& box, const Anchor&);
Change geometry(const Measurement& box, Rect target, const Anchor&, const Anchor& previous);
Rect adjust(Rect original, int handle, Point delta, const std::vector<Rect>& targets, float threshold, Guides&);
Point grip(const Rect&, int handle);
bool contains(const Rect&, Point);
bool usable(const Rect&);
std::string pixels(float value);
} // namespace azurerender::ui_editor
