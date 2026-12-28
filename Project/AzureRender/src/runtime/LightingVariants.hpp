#pragma once

#include "ecs/LightingSelector.hpp"
#include "runtime/SceneDocument.hpp"
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace azurerender {
class RuntimeLifecycle;

// The level owns these immutable, decoded values. Selection only touches
// the frame snapshot. No replacements are made in the ECS or asset cache.
struct LightingVariants {
    struct Member {
        std::string id;
        std::size_t index;
        std::uint32_t mask;
    };
    struct Light {
        std::string id;
        std::size_t index;
        std::array<float, 3> color;
        float intensity;
        bool enabled;
        std::array<float, 3> direction;
        float radius;
        LightFalloff falloff;
        float falloffExponent;
        float specularScale;
    };
    struct Entry {
        std::string name;
        RenderSettings settings;
        std::shared_ptr<const scene::RenderComponentSet> sky;
        std::vector<Light> lights;
        std::optional<float> irradianceIntensity;
    };
    struct SkyView {
        std::string name;
        // One small projected component per lighting preset. No copies of
        // meshes, shader programs, animation graphs, or light arrays.
        std::vector<std::shared_ptr<const scene::RenderComponentSet>> skies;
    };

    std::string selector;
    std::size_t initial = 0;
    std::size_t skyNode = 0;
    std::vector<Member> members;
    std::vector<Entry> entries;
    std::string skySelector;
    std::size_t initialSky = 0;
    std::vector<Member> skyMembers;
    std::vector<SkyView> skyViews;

    static std::shared_ptr<LightingVariants> compile(nlohmann::json& document);
    [[nodiscard]] const Entry& apply(SceneDocument& frame, RuntimeLifecycle& runtime,
                                     const SkyView** selectedView = nullptr) const;
};
} // namespace azurerender
