#pragma once
#include "runtime/SceneDocument.hpp"
#include "scene/RenderResourceReferences.hpp"
#include "scene/SceneDescription.hpp"
#include <algorithm>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace azurerender {

// Tracks the resource snapshot acknowledged by a successful renderer load.
// The editor host owns this state and uses it only on its main thread.
class EditorRenderResourceState final {
public:
    [[nodiscard]] static scene::SceneDescription describe(const SceneDocument& document) {
        auto description = document.renderDescription();
        const auto referenced = scene::referencedRenderResources(description.nodes);
        description.resources.erase(std::remove_if(description.resources.begin(), description.resources.end(),
            [&](const auto& resource) { return referenced.count(resource.id) == 0; }), description.resources.end());
        return description;
    }

    [[nodiscard]] bool needsReload(const SceneDocument& document) const {
        return needsReload(document, document.renderSettings.pipeline);
    }

    using Pipeline = std::optional<RenderPipelineSelection>;
    [[nodiscard]] bool needsReload(const SceneDocument& document, const Pipeline& pipeline) const {
        return !loaded_ || pipeline_ != pipeline || worldChanged(document) || *loaded_ != signature(document);
    }
    const Pipeline& pipeline() const noexcept { return pipeline_; }
    const SkySettings& loadedSky() const noexcept { return sky_; }
    // Preserve the most recent displayed controls, including edits made after
    // upload. A pending or rejected image must never borrow their new values.
    void applyResidentSky(SkySettings& frame) {
        if (sky_.world.studioLight == frame.world.studioLight) sky_ = frame;
        else frame = sky_;
    }

    bool worldChanged(const SceneDocument& document) const {
        return sky_.world.studioLight != document.renderSettings.sky.world.studioLight;
    }

    bool onlyStudioLightChanged(const SceneDocument& document, const Pipeline& pipeline) const {
        return loaded_ && pipeline_ == pipeline && document.renderSettings.sky.world.selected() &&
               worldChanged(document) && *loaded_ == signature(document);
    }

    template<class Loader>
    void load(const SceneDocument& document, Loader&& loader) {
        load(document, document.renderSettings.pipeline, std::forward<Loader>(loader));
    }

    template<class Loader>
    void load(const SceneDocument& document, Pipeline pipeline, Loader&& loader) {
        auto submitted = signature(document);
        std::forward<Loader>(loader)();
        loaded_ = std::move(submitted);
        pipeline_ = std::move(pipeline);
        sky_ = document.renderSettings.sky;
    }

private:
    std::optional<std::string> loaded_;
    Pipeline pipeline_;
    SkySettings sky_;

    static std::string signature(const SceneDocument& document) {
        std::string result;
        const auto append = [&](std::string_view field) {
            result += std::to_string(field.size()) + ":";
            result.append(field);
        };
        append(sceneTypeName(document.renderSettings.sceneType));
        const auto referenced = scene::referencedRenderResources(document.nodes);
        const auto isReferenced = [&](const SceneResource& resource) { return referenced.count(resource.id) != 0; };
        append(std::to_string(std::count_if(document.resources.begin(), document.resources.end(), isReferenced)));
        for (const auto& resource : document.resources) {
            if (!isReferenced(resource)) continue;
            append(resource.id);
            append(resource.path.generic_u8string());
        }
        const auto usesRenderResources = [](const SceneNode& node) {
            return !node.resourceId.empty() || !node.resolvedMaterials.empty()
                || !scene::componentMeshReference(node.renderComponents.get()).empty()
                || (node.objectShadow && node.objectShadow->enabled);
        };
        append(std::to_string(std::count_if(document.nodes.begin(), document.nodes.end(), usesRenderResources)));
        for (const auto& node : document.nodes) {
            if (!usesRenderResources(node)) continue;
            append(node.id);
            append(node.resourceId);
            append(scene::componentMeshReference(node.renderComponents.get()));
            append(node.objectShadow && node.objectShadow->enabled ? "1" : "0");
            append(std::to_string(node.resolvedMaterials.size()));
            for (const auto& [slot, binding] : node.resolvedMaterials) {
                append(slot);
                append(binding.path);
                append(binding.fingerprint);
            }
        }
        return result;
    }
};

} // namespace azurerender
