#pragma once

#include "ecs/IVolumeComponent.hpp"
#include "ecs/PostProcessVolume.hpp"
#include "render/FeatureSettingsBag.hpp"
#include "runtime/ComponentRegistry.hpp"

namespace azurerender {
namespace detail {
template<class T>
class VolumeRule final : public ecs::IVolumeComponent {
public:
    using Blend = std::function<void(T&, const T&, float)>;

    VolumeRule(std::string id, Blend blend, T RenderSettings::* projection)
        : id_(std::move(id)), blend_(std::move(blend)), projection_(projection) {
        if (!blend_) throw std::invalid_argument("Missing volume blend rule: " + id_);
    }
    const std::string& typeId() const noexcept override { return id_; }
    std::type_index valueType() const noexcept override { return typeid(T); }
    bool present(const ecs::World& world, ecs::Entity entity) const override {
        return world.has<T>(entity);
    }
    void blend(const ecs::World& world, ecs::Entity entity, float weight,
               const RenderSettings& base, FeatureSettingsBag& output) const override {
        if (const auto* source = world.tryGet<T>(entity)) {
            auto& settings = projection_ ? output.getOrAdd<T>(id_, base.*projection_)
                                         : output.getOrAdd<T>(id_, T{});
            blend_(settings, *source, weight);
        }
    }
    void project(const FeatureSettingsBag& values, RenderSettings& settings) const override {
        if (!projection_) return;
        if (const auto* value = values.find<T>(id_)) settings.*projection_ = *value;
    }

private:
    std::string id_;
    Blend blend_;
    T RenderSettings::* projection_;
};
} // namespace detail

// Registration installs one ECS binding, reflected defaults/codec and blend
// rule. Existing fixed fields may opt into a projection for legacy consumers.
template<class T>
void registerVolumeComponent(ComponentRegistry& registry, reflection::Type type,
                             std::string label, typename detail::VolumeRule<T>::Blend blend,
                             T RenderSettings::* projection = nullptr) {
    const auto id = type.name;
    auto rule = std::make_shared<detail::VolumeRule<T>>(id, std::move(blend), projection);
    registry.registerVolume<T>(std::move(type), std::move(rule));
    registry.setPresentation(id, {std::move(label), "环境渲染", {ecs::PostProcessVolumeComponent::kTypeId}});
}

void registerBuiltinVolumes(ComponentRegistry& registry);
} // namespace azurerender
