#pragma once

#include "scene/MeshStrands.hpp"
#include <vector>

struct LoadedAsset;

namespace azurerender::strands {

using Vec4 = std::array<float, 4>;
// std430. The two 16-bit indices select compatible guides on the growth surface.
struct Root {
    Vec4 positionLength;
    std::uint32_t normal, direction, pigment, guides;
    Vec4 clumpBlend;
};
struct Anchor {
    Vec4 positionLength, direction, normal;
};
static_assert(sizeof(Root) == 48 && sizeof(Anchor) == 48);
struct Groom {
    std::vector<Root> roots;
    std::vector<Anchor> anchors;
    double area = 0;
};

Groom buildGroom(const LoadedAsset&, const scene::MeshStrands&);
} // namespace azurerender::strands
