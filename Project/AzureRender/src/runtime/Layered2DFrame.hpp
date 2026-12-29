#pragma once

#include "assets/Layered2DProjection.hpp"
#include <algorithm>
#include <cmath>
#include <set>
#include <stdexcept>

namespace azurerender {
// Compose a uniform fit after sampling the individual layers. Coordinates
// are in the unprojected stage. Sprite centers, including separate face
// parts, move around the same group origin and share the same scale.
struct Layered2DFrame {
    using Rect=Layered2DProjection::Rect;
    static bool valid(const Rect& r) {
        return r[0]>=0 && r[1]>=0 && r[2]>=.001F && r[3]>=.001F &&
               r[0]+r[2]<=1.000001F && r[1]+r[3]<=1.000001F;
    }

    static float fit(const Rect& reference,const Rect& box) {
        return std::min(box[2]/reference[2],box[3]/reference[3]);
    }

    // next is a transaction's private candidate. A live drag always starts
    // from its accepted pose and can undo the previous fit in one transform.
    static void apply(const Layered2DScene& scene, Layered2DState& next,
                      const std::vector<std::string>& layers, const Rect& reference,
                      const Rect& from, const Rect& to) {
        if (!valid(reference) || !valid(from) || !valid(to) || layers.empty() || layers.size()>scene.items.size())
            throw std::invalid_argument("Invalid layer frame");
        const auto ratio=fit(reference,to)/fit(reference,from);
        std::set<std::string> remaining(layers.begin(),layers.end());
        if (remaining.size()!=layers.size()) throw std::invalid_argument("Duplicate layer in frame");
        for (const auto& item : scene.items) {
            if (!remaining.erase(item.id)) continue;
            const auto found=next.poses.find(item.id);
            if (found==next.poses.end()) throw std::invalid_argument("Layer frame requires a sampled pose");
            if (from==to) continue;
            auto& pose=found->second;
            for (unsigned i=0; i<2; ++i) {
                const float a=(from[i]+from[i+2]*.5F)*scene.size[i];
                const float b=(to[i]+to[i+2]*.5F)*scene.size[i];
                const float center=item.rect[i]+item.rect[i+2]*.5F;
                pose.offset[i]=(center+pose.offset[i]-a)*ratio+(b-center);
                if (!(std::abs(pose.offset[i])<=100000.F)) throw std::invalid_argument("Layer frame outside stage limits");
            }
            pose.scale*=ratio;
            if (!(pose.scale>=.01F && pose.scale<=100.F)) throw std::invalid_argument("Layer frame scale out of range");
        }
        if (!remaining.empty()) throw std::invalid_argument("Unknown layer in frame");
    }
};
} // namespace azurerender
