#pragma once

#include "ecs/LightingSelector.hpp"
#include "runtime/SceneDocument.hpp"
#include <cstdint>
#include <memory>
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
    };

    std::string selector;
    std::size_t initial = 0;
    std::size_t skyNode = 0;
    std::vector<Member> members;
    std::vector<Entry> entries;

    static std::shared_ptr<LightingVariants> compile(nlohmann::json& document);
    [[nodiscard]] const Entry& apply(SceneDocument& frame, RuntimeLifecycle& runtime) const;
};
} // namespace azurerender
