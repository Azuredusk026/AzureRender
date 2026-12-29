#pragma once

#include "ecs/Entity.hpp"
#include <map>
#include <memory>
#include <string>
#include <typeindex>

namespace azurerender {
struct RenderSettings;
class FeatureSettingsBag;

namespace ecs {
class World;

// A registered rule is shared by all volumes of one reflected type. Per-entity
// data lives in World. ComponentRegistry owns its defaults and versioned codec.
class IVolumeComponent {
public:
    virtual ~IVolumeComponent() = default;
    [[nodiscard]] virtual const std::string& typeId() const noexcept = 0;
    [[nodiscard]] virtual std::type_index valueType() const noexcept = 0;
    [[nodiscard]] virtual bool present(const World& world, Entity entity) const = 0;
    virtual void blend(const World& world, Entity entity, float weight,
                       const RenderSettings& base, FeatureSettingsBag& output) const = 0;
    virtual void project(const FeatureSettingsBag&, RenderSettings&) const {}
};

using VolumeRules = std::map<std::string, std::shared_ptr<const IVolumeComponent>>;
} // namespace ecs
} // namespace azurerender
