#include "app/view/ViewNavigation.hpp"

#include "app/QaProfile.hpp"
#include "scene/SceneDescription.hpp"

#include <stdexcept>

namespace azurerender {
namespace {
constexpr float pi = 3.14159265358979323846F;
}

void ViewNavigation::overrideViewport(Point eye, Point focus) noexcept {
    position = eye;
    target = focus;
    rotating = false;
}

void ViewNavigation::follow(Point eye, Point focus) noexcept {
    overrideViewport(eye, focus);
    angle = 0;
}

void ViewNavigation::advance(float seconds) noexcept {
    if (rotating) angle += seconds * speed;
}

void ViewNavigation::step(int direction) noexcept {
    angle += static_cast<float>(direction) * (pi / 36.F);
    rotating = false;
}

void ViewNavigation::resetRotation() noexcept {
    rotating = true;
    speed = ViewNavigation{}.speed;
}

void ViewNavigation::quarterTurn(std::uint32_t index) {
    if (index >= 4) throw std::invalid_argument("Invalid inspection angle");
    *this = ViewNavigation{};
    angle = pi * .25F + static_cast<float>(index) * pi * .5F;
    rotating = false;
}

void ViewNavigation::orbit(bool turntable) noexcept {
    position = kSubjectView.position;
    target = kSubjectView.target;
    angle = turntable ? 2.F * pi * .75F : 0.F;
    speed = turntable ? 2.F * pi / 16.F : .20F;
    rotating = true;
}

void ViewNavigation::frame(const QaCameraPreset& camera, bool keepOrbit) noexcept {
    if (camera.framing == QaFraming::Scene) return;
    position = camera.position;
    target = camera.target;
    const bool orbiting = keepOrbit && camera.framing == QaFraming::Subject;
    if (!orbiting) angle = camera.angle;
    rotating = orbiting || camera.framing == QaFraming::Sweep;
    if (camera.framing == QaFraming::Sweep) speed = .60F;
}

bool ViewNavigation::centerSubject(const scene::SceneDescription& scene, Point minimum, Point maximum) {
    if (scene.resources.empty()) return false;
    const Point center{(minimum[0] + maximum[0]) * .5F, (minimum[1] + maximum[1]) * .5F,
                       (minimum[2] + maximum[2]) * .5F};
    const auto world = scene::resolveNodeWorldTransforms(scene);
    for (std::size_t index = 0; index < scene.nodes.size(); ++index) {
        const auto& node = scene.nodes[index];
        if (!node.visible || node.resourceId != scene.resources.front().id) continue;
        const auto& m = world[index];
        for (unsigned axis = 0; axis < 3; ++axis)
            target[axis] = static_cast<float>(m[axis] * center[0] + m[4 + axis] * center[1]
                + m[8 + axis] * center[2] + m[12 + axis]);
        position = {target[0], target[1] + 1.06F, target[2] + 3.55F};
        return true;
    }
    return false;
}
} // namespace azurerender
