#include "app/HudGeometry.hpp"

#include <stb_easy_font.h>

#include <algorithm>
#include <stdexcept>

namespace azurerender {
namespace {

void prepareText(std::string& text) {
    for (char& c : text)
        if (c != '\n' && (c < ' ' || c > '~')) c = '?';
}

std::uint8_t alpha(float value) { return value > 0 ? static_cast<std::uint8_t>(std::min(value, 1.F) * 255.F) : 0; }

} // namespace

const std::vector<HudVertex>& HudGeometry::build(std::uint32_t width, std::uint32_t height, HudContent content) {
    if (!width || !height) throw std::invalid_argument("HUD requires a nonempty viewport");
    // stb stores spacing per translation unit. Set it once, before measuring any text.
    [[maybe_unused]] static const bool initialized = (stb_easy_font_spacing(-.25F), true);
    width_ = static_cast<float>(width);
    height_ = static_cast<float>(height);
    vertices_.clear();
    vertices_.reserve(kMaxVertices);
    const float scale = std::clamp(height_ / 720.F, 1.F, 1.5F);
    if (content.fade > 0) rectangle(0, 0, width_, height_, {2, 5, 10, alpha(content.fade)});

    if (!content.title.empty()) {
        prepareText(content.title);
        prepareText(content.subtitle);
        const auto centered = [&](std::string& value, float y, float size, Color color) {
            const auto span = static_cast<float>(stb_easy_font_width(value.data())) * size;
            text(value, (width_ - span) * .5F, y, size, color);
        };
        const float size = scale * 1.65F;
        const auto opacity = alpha(content.titleOpacity);
        const float y = height_ * .43F;
        centered(content.title, y, size, {226, 246, 250, opacity});
        centered(content.subtitle, y + 28.F * size, size * .58F, {83, 216, 238, opacity});
    }
    if (!content.panel.empty()) {
        prepareText(content.panel);
        const float w = static_cast<float>(stb_easy_font_width(content.panel.data())) * scale;
        const float h = static_cast<float>(stb_easy_font_height(content.panel.data())) * scale;
        constexpr float inset = 18.F;
        const float right = inset + std::min(w + 36.F, width_ - 2 * inset);
        const float bottom = inset + (h + 32.F);
        rectangle(inset, inset, right, bottom, {7, 15, 27, 224});
        rectangle(inset, inset, inset + 5.F, bottom, {54, 207, 232, 255});
        text(content.panel, inset + 18.F, inset + 16.F, scale, {218, 241, 248, 255});
    }
    return vertices_;
}

void HudGeometry::quad(const std::array<Point, 4>& corners, Color color) {
    if (vertices_.size() + 6 > kMaxVertices) return;
    for (int i : {0, 1, 2, 0, 2, 3}) {
        const auto& p = corners[i];
        vertices_.push_back({{p[0] / width_ * 2.F - 1.F, p[1] / height_ * 2.F - 1.F}, color});
    }
}

void HudGeometry::rectangle(float x0, float y0, float x1, float y1, Color color) {
    quad({{{x0, y0}, {x1, y0}, {x1, y1}, {x0, y1}}}, color);
}

void HudGeometry::text(std::string& value, float x, float y, float scale, Color color) {
    // stb emits four vertices per quad. Each vertex occupies sixteen bytes
    // (xyz and packed color). Every glyph in this call uses the same color.
    constexpr std::size_t stride = 4;
    constexpr std::size_t floatsPerQuad = 4 * stride;
    constexpr std::size_t maxQuads = 2048;
    glyphs_.resize(maxQuads * floatsPerQuad);
    const auto capacity = std::min(maxQuads, (kMaxVertices - vertices_.size()) / 6);
    const int count = stb_easy_font_print(0, 0, value.data(), color.data(), glyphs_.data(),
                                          static_cast<int>(capacity * floatsPerQuad * sizeof(float)));
    for (int i = 0; i < count; ++i) {
        std::array<Point, 4> corners{};
        for (std::size_t j = 0; j < corners.size(); ++j) {
            const auto offset = static_cast<std::size_t>(i) * floatsPerQuad + j * stride;
            corners[j] = {x + glyphs_[offset] * scale, y + glyphs_[offset + 1] * scale};
        }
        quad(corners, color);
    }
}

} // namespace azurerender
