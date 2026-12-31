#pragma once

#include <array>
#include <cstdint>

namespace azurerender {
namespace scene { struct SceneDescription; }
struct QaCameraPreset;

// One navigation state per viewport. Editor overrides preserve the model angle,
// whereas a runtime camera supplies its complete pose.
class ViewNavigation {
public:
    using Point = std::array<float, 3>;
    Point position{2.8F, 2.1F, 3.2F};
    Point target{};
    float angle = 0;
    float speed = .65F;
    bool rotating = true;

    void overrideViewport(Point eye, Point focus) noexcept;
    void follow(Point eye, Point focus) noexcept;
    void advance(float seconds) noexcept;
    void step(int direction) noexcept;
    void resetRotation() noexcept;
    void quarterTurn(std::uint32_t index);
    void orbit(bool turntable) noexcept;
    void frame(const QaCameraPreset& camera, bool keepOrbit = false) noexcept;
    bool centerSubject(const scene::SceneDescription&, Point minimum, Point maximum);
};
} // namespace azurerender
