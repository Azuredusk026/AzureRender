#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace azurerender {

struct HudContent {
    std::string panel;
    std::string title;
    std::string subtitle;
    float titleOpacity = 1;
    float fade = 0;
};

struct HudVertex {
    std::array<float, 2> position;
    std::array<std::uint8_t, 4> color;
};
static_assert(sizeof(HudVertex) == 12);

class HudGeometry {
  public:
    static constexpr std::size_t kMaxVertices = 24576;

    // Storage is reused on the next call. The host uploads the returned range once.
    [[nodiscard]] const std::vector<HudVertex>& build(std::uint32_t width, std::uint32_t height,
                                                      HudContent content);

  private:
    using Point = std::array<float, 2>;
    using Color = std::array<std::uint8_t, 4>;
    void quad(const std::array<Point, 4>& corners, Color color);
    void rectangle(float x0, float y0, float x1, float y1, Color color);
    void text(std::string& value, float x, float y, float scale, Color color);

    float width_ = 0;
    float height_ = 0;
    std::vector<HudVertex> vertices_;
    std::vector<float> glyphs_;
};

} // namespace azurerender
