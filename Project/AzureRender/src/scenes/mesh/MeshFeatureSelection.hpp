#pragma once
#include "render/RendererProfile.hpp"
#include "render/RenderSettings.hpp"

namespace azurerender::mesh {
// Attachment and program choices are frozen for one loaded mesh view.
struct MeshFeatureSelection {
    bool shadows = true;
    bool reflections = true;
    bool outline = true;
    bool depthOnly = false;

    static MeshFeatureSelection from(const RendererProfile* profile) {
        if (!profile) return {};
        profile->validate();
        const bool depth = profile->depthOnly();
        const bool color = profile->enables("opaque-transparent");
        MeshFeatureSelection features{profile->enables("shadows"), profile->enables("reflections"),
                                      profile->enables("outline-post"), depth};
        if (!profile->enables("skinning-culling") || color == depth)
            throw std::invalid_argument("Mesh profiles require geometry and one color or depth output");
        if (depth && (features.shadows || features.reflections || features.outline))
            throw std::invalid_argument("Depth-only mesh views cannot request color features");
        return features;
    }

    bool operator==(const MeshFeatureSelection& other) const noexcept {
        return shadows == other.shadows && reflections == other.reflections &&
               outline == other.outline && depthOnly == other.depthOnly;
    }

    void apply(RenderSettings& settings) const {
        if (depthOnly && settings.antiAliasing == 3) settings.antiAliasing = 0;
        if (!reflections) settings.screenSpaceReflection.enabled = false;
        if (!outline) {
            settings.silhouetteOutlineEnabled = false;
            settings.innerOutlineEnabled = false;
            settings.outline.silhouetteWidthPixels = 0;
        }
    }
};
} // namespace azurerender::mesh
