#pragma once

#include "assets/Layered2DState.hpp"
#include <algorithm>
#include <cmath>

namespace azurerender {

// Canvas pixels before the vertex shader's local animation. A region may be
// screen-aligned, or follow a posed layer's rigid transform and depth plane.
// Animating individual hairs must not move a pointer target under the cursor.
struct Layered2DProjection {
    using Point = std::array<float, 2>;
    using Rect = std::array<float, 4>;
    Point offset{};
    float scale = 1;
    bool visible = true;

    static float density(const Layered2DScene& scene, float zoom, float width, float height) {
        return std::max(width / scene.size[0], height / scene.size[1]) * zoom;
    }
    static Point shift(const Layered2DScene& scene, const Layered2DState& state,
                       const Layered2DScene::Item& item) {
        const float depth = item.depth - state.projection[2];
        Point result{};
        for (unsigned i = 0; i < 2; ++i)
            result[i] = (scene.camera[i] + state.camera[i]) * item.parallax + depth * state.projection[i];
        return result;
    }
    static Layered2DProjection make(const Layered2DScene& scene, const Layered2DState& state,
                                    Point viewport, std::string_view layer = {}) {
        Layered2DProjection p;
        p.scale = density(scene, state.zoom, viewport[0], viewport[1]);
        for (unsigned i = 0; i < 2; ++i) p.offset[i] = (viewport[i] - scene.size[i] * p.scale) * .5F;
        if (layer.empty()) return p;
        auto item = std::find_if(scene.items.begin(), scene.items.end(), [&](const auto& v) { return v.id == layer; });
        if (item == scene.items.end()) throw std::invalid_argument("Unknown 2D region layer");
        const auto delta = shift(scene, state, *item);
        Layered2DPose pose;
        if (auto it = state.poses.find(item->id); it != state.poses.end()) pose = it->second;
        for (unsigned i = 0; i < 2; ++i) {
            const float center = item->rect[i] + item->rect[i+2] * .5F;
            p.offset[i] += ((1 - pose.scale) * center + pose.offset[i] - delta[i]) * p.scale;
        }
        p.scale *= pose.scale;
        p.visible = item->tint[3] * pose.opacity > 0;
        return p;
    }
    Rect project(const Rect& rect) const {
        return {offset[0] + rect[0]*scale, offset[1] + rect[1]*scale, rect[2]*scale, rect[3]*scale};
    }
    Point unproject(Point position) const {
        return {(position[0] - offset[0])/scale, (position[1] - offset[1])/scale};
    }
    static bool valid(const Rect& rect, Point canvas) {
        for (unsigned i = 0; i < 2; ++i) {
            if (!(rect[i] >= 0 && rect[i+2] > 0 && rect[i] + rect[i+2] <= canvas[i] + .0001F))
                return false;
        }
        return true;
    }
};

} // namespace azurerender
