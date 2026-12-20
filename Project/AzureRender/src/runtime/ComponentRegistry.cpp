#include "runtime/ComponentRegistry.hpp"

namespace azurerender {
std::shared_ptr<const scene::RenderComponentSet>
ComponentRegistry::projectRenderComponents(const Json& components) const {
    std::shared_ptr<scene::RenderComponentSet> snapshot;
    for (const auto& item : components.items()) {
        const auto project = projections_.find(item.key());
        if (project == projections_.end()) continue;
        if (!snapshot) snapshot = std::make_shared<scene::RenderComponentSet>();
        snapshot->values.emplace(item.key(), project->second(item.value()));
        snapshot->envelopes[item.key()] = item.value();
    }
    return snapshot;
}

void ComponentRegistry::add(ComponentBinding value) {
    if (sealed_) throw std::logic_error("Component registration is sealed");
    metadata_->type(value.type);
    if (!value.install || !value.encode || !value.remove || !value.contains || !value.defaults || !value.validate)
        throw std::invalid_argument("Incomplete component binding: " + value.type);
    const auto name = value.type;
    if (!bindings_.emplace(name, std::move(value)).second)
        throw std::invalid_argument("Duplicate component binding: " + name);
}
const ComponentBinding& ComponentRegistry::binding(const std::string& type) const {
    auto found = bindings_.find(type);
    if (found == bindings_.end()) throw std::invalid_argument("Unknown component binding: " + type);
    return found->second;
}
void ComponentRegistry::install(const std::string& type, ecs::World& world, ecs::Entity entity,
                                const Json& value) const {
    if (!world.valid(entity)) throw std::invalid_argument("Invalid component entity");
    binding(type).install(world, entity, value);
}
Json ComponentRegistry::encode(const std::string& type, const ecs::World& world, ecs::Entity entity) const {
    if (!world.valid(entity)) throw std::invalid_argument("Invalid component entity");
    return binding(type).encode(world, entity);
}
void ComponentRegistry::remove(const std::string& type, ecs::World& world, ecs::Entity entity) const {
    if (!world.valid(entity)) throw std::invalid_argument("Invalid component entity");
    binding(type).remove(world, entity);
}
bool ComponentRegistry::contains(const std::string& type, const ecs::World& world, ecs::Entity entity) const {
    const auto& value = binding(type);
    return world.valid(entity) && value.contains(world, entity);
}
Json ComponentRegistry::defaults(const std::string& type) const { return binding(type).defaults(); }
void ComponentRegistry::validate(const std::string& type, const Json& value) const {
    binding(type).validate(value);
}
void ComponentRegistry::validateWrite(const std::string& type, const std::string& field, const Json& value,
                                      bool toolAccess) const {
    const auto& descriptor = metadata_->type(type);
    for (const auto& property : descriptor.properties) {
        if (property.name != field) continue;
        if (property.readOnly || (toolAccess && !property.toolVisible))
            throw std::invalid_argument("Property is not writable: " + field);
        if (!property.validate) throw std::invalid_argument("Property has no validator: " + field);
        property.validate(value);
        return;
    }
    throw std::invalid_argument("Unknown property: " + field);
}
Json ComponentRegistry::describe(const std::string& type) const {
    binding(type);
    const auto& descriptor = metadata_->type(type);
    Json properties = Json::array();
    for (const auto& property : descriptor.properties)
        properties.push_back({{"name", property.name},
                              {"label", property.label},
                              {"kind", static_cast<int>(property.kind)},
                              {"minimum", property.minimum},
                              {"maximum", property.maximum},
                              {"category", property.category},
                              {"tooltip", property.tooltip},
                              {"readOnly", property.readOnly},
                              {"toolVisible", property.toolVisible},
                              {"unit", property.unit},
                              {"directionAngles", property.directionAngles},
                              {"precision", property.precision},
                              {"batchEditable", property.batchEditable},
                              {"reference", property.reference},
                              {"assetTypes", property.assetTypes},
                              {"referenceDefault", property.referenceDefault}});
    const auto found = presentations_.find(type);
    const auto info = found == presentations_.end() ? ComponentPresentation{type, "扩展"} : found->second;
    std::string enabled, visible;
    for (const auto& field : descriptor.properties)
        if (field.kind == reflection::Kind::Boolean) {
            if (field.name == "enabled") enabled = field.name;
            if (field.name == "visible") visible = field.name;
        }
    return {{"type", type},
            {"id", descriptor.id},
            {"version", descriptor.version},
            {"properties", properties},
            {"label", info.label},
            {"category", info.category},
            {"requires", info.requires},
            {"conflicts", info.conflicts},
            {"removable", info.removable},
            {"multiple", false},
            {"enabledField", enabled},
            {"visibleField", visible}};
}
void ComponentRegistry::validateComposition(const Json& components) const {
    for (const auto& component : components.items()) {
        const auto& type = component.key();
        binding(type);
        const auto presentation = presentations_.find(type);
        if (presentation == presentations_.end()) continue;
        for (const auto& required : presentation->second.requires) {
            if (!components.contains(required))
                throw std::invalid_argument(type + ": missing component " + required);
        }
        for (const auto& conflict : presentation->second.conflicts) {
            if (components.contains(conflict))
                throw std::invalid_argument(type + ": incompatible component " + conflict);
        }
    }
}
} // namespace azurerender
