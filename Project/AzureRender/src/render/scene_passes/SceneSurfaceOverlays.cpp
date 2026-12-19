#include "render/scene_passes/SceneSurfaceOverlays.hpp"

#include "render/MaterialPipelinePolicy.hpp"
#include "render/SceneInstanceSnapshot.hpp"

#include <algorithm>
#include <stdexcept>

namespace azurerender {
void SceneSurfaceOverlays::Demand::include(const AssetMaterial& material, bool vertexColor) noexcept {
    if (opaqueSurfaceOverlay(material)) streams[vertexColor] = true;
}

void SceneSurfaceOverlays::Demand::include(const LoadedAsset& mesh) noexcept {
    for (const auto& material : mesh.materials)
        include(material, material.unlitTextureLayers.useVertexColor && !mesh.vertexColors.empty());
}

void SceneSurfaceOverlays::initialize(rhi::IRhi& backend, const Demand& demand,
                                      const rhi::GraphicsPipelineDesc& color,
                                      const rhi::GraphicsPipelineDesc& snapshot) {
    reset();
    if (!demand.streams[0] && !demand.streams[1]) return;
    backend_ = &backend;
    try {
        for (const auto target : {Target::Color, Target::Snapshot}) {
            auto desc = target == Target::Color ? color : snapshot;
            if (desc.vertexBindings.size() < 2 || !desc.colorAttachmentCount)
                throw std::invalid_argument("Surface overlays require a color attachment and a second vertex stream");
            desc.alphaBlend = true;
            desc.depthWrite = false;
            desc.depthCompare = VK_COMPARE_OP_LESS_OR_EQUAL;
            desc.primaryColorBlend = rhi::PrimaryColorBlend::Additive;
            desc.colorWriteMasks.assign(desc.colorAttachmentCount, 0);
            desc.colorWriteMasks[0] = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT;
            for (const bool colored : {false, true}) {
                if (!demand.streams[colored]) continue;
                desc.vertexBindings[1].stride = colored ? sizeof(std::array<float, 4>) : 0;
                auto& variants = pipelines_[static_cast<unsigned>(target)][colored];
                for (const bool doubleSided : {false, true}) {
                    desc.cullMode = doubleSided || color.cullMode == VK_CULL_MODE_NONE
                        ? VK_CULL_MODE_NONE : VK_CULL_MODE_BACK_BIT;
                    for (const bool mirrored : {false, true}) {
                        desc.frontFace = mirrored ? VK_FRONT_FACE_CLOCKWISE : VK_FRONT_FACE_COUNTER_CLOCKWISE;
                        auto& handle = variants[surfaceFacingIndex(doubleSided, mirrored)];
                        handle = backend.createGraphicsPipeline(desc);
                        if (!handle) throw std::runtime_error("Surface overlay pipeline creation returned a null handle");
                    }
                }
            }
        }
    } catch (...) {
        reset();
        throw;
    }
}

void SceneSurfaceOverlays::reset() noexcept {
    if (!backend_) return;
    for (auto& target : pipelines_) for (auto& stream : target) for (auto& handle : stream) {
        if (handle) backend_->destroyPipeline(handle);
        handle = VK_NULL_HANDLE;
    }
    backend_ = nullptr;
}

VkPipeline SceneSurfaceOverlays::pipeline(Target target, bool vertexColor, bool doubleSided, bool mirrored) const noexcept {
    return pipelines_[static_cast<unsigned>(target)][vertexColor][surfaceFacingIndex(doubleSided, mirrored)];
}

bool SceneSurfaceOverlays::bind(rhi::ICommandRecorder& commands, const RecordingBufferSet& buffers,
                                std::uint32_t key, const LoadedAsset& mesh) {
    if (std::none_of(mesh.materials.begin(), mesh.materials.end(), opaqueSurfaceOverlay)) return false;
    commands.bindVertexBuffer(buffers.vertices.at(key), 0);
    commands.bindIndexBuffer(buffers.indices.at(key), 0);
    return true;
}

bool SceneSurfaceOverlays::eligible(Target target, const AssetMaterial& material) noexcept {
    return opaqueSurfaceOverlay(material) && (target == Target::Color || !material.nprDiffuse.screenLightingNormal);
}
} // namespace azurerender
