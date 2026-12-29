#include "render/RendererProfile.hpp"

#include <array>

namespace azurerender {
namespace {

const std::array<RendererProfile, 4> profiles{{
    {"standard-3d", {"skinning-culling", "shadows", "opaque-transparent", "reflections", "outline-post",
                     "lens", "bloom", "display", "screen-chromatic", "screen-move", "screen-glitch",
                     "screen-blackout", "screen-noise", "screen-signal", "frame-hold"}},
    {"layered-2d", {"layered-2d", "lens", "bloom", "display", "screen-chromatic", "screen-move",
                    "screen-glitch", "screen-blackout", "screen-noise", "screen-signal", "frame-hold"}},
    {"pathtracing", {"pathtracing", "lens", "bloom", "display", "screen-chromatic", "screen-move",
                     "screen-noise", "screen-signal", "frame-hold"}},
    {"depth-only", {"skinning-culling", "depth-only"}}
}};

} // namespace

void RendererProfile::validate() const {
    RenderPipelineSelection{id, features}.validate();
    if (features.empty()) throw std::invalid_argument("A renderer profile requires features");
    if (depthOnly() && (enables("display") || enables("bloom") || enables("layered-2d") || enables("pathtracing")))
        throw std::invalid_argument("A depth-only view cannot compose a color output");
    if (enables("bloom") && !enables("display"))
        throw std::invalid_argument("Bloom requires a display composite");
}

const RendererProfile& RendererProfile::named(std::string_view id) {
    for (const auto& profile : profiles)
        if (profile.id == id) return profile;
    throw std::invalid_argument("Unknown renderer profile: " + std::string(id));
}

const RendererProfile& RendererProfile::select(std::string_view renderer, bool layered) {
    if (layered) return named("layered-2d");
    return named(renderer == "pathtracing" ? "pathtracing" : "standard-3d");
}
} // namespace azurerender
