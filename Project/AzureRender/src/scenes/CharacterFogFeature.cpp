#include "scenes/CharacterViewFogFeature.hpp"
#include "diagnostics/RuntimeDiagnostics.hpp"
#include "resources/BinaryFile.hpp"
#include "render/FogVolumeData.hpp"
namespace azurerender {
namespace {
FogVolumeData sceneFogVolume(const ViewFogBinding &binding) {
    if (!binding.asset.empty())
        return FogVolumeData::load(std::filesystem::u8path(binding.asset));
    FogVolumeData identity;
    identity.dimensions = {1, 1, 1};
    identity.rgba16f = {0, 0, 0, 0x3c00};
    return identity;
}
} // namespace
CharacterSceneRenderer::ViewFogFeature::ViewFogFeature(rhi::IRhi &rhi, const ViewFogBinding &binding,
                                                       unsigned frames, const std::string &shaderDirectory)
    : backend(rhi),
      gpu(rhi, binding, sceneFogVolume(binding), frames,
          binding.generatedHeightVolume ? readBinaryFile(shaderDirectory + "/view_fog_generate.comp.spv")
                                        : std::vector<char>{}) {}

CharacterSceneRenderer::ViewFogFeature::~ViewFogFeature() { releasePipelines(); }

void CharacterSceneRenderer::ViewFogFeature::releasePipelines() noexcept {
    for (auto &pipeline : surface) {
        if (pipeline)
            backend.destroyPipeline(pipeline);
        pipeline = VK_NULL_HANDLE;
    }
    for (auto &composite : materials)
        for (auto &color : composite)
            for (auto &pipeline : color) {
                if (pipeline)
                    backend.destroyPipeline(pipeline);
                pipeline = VK_NULL_HANDLE;
            }
}

void CharacterSceneRenderer::ViewFogFeature::initializePipelines(
    CharacterSceneRenderer &owner, const RenderContext &context, const rhi::GraphicsPipelineDesc &base,
    bool indexed, bool computeSkinning, const LoadedAsset &primary,
    const std::vector<std::unique_ptr<AdditionalResource>> &additional) {
    releasePipelines();
    VkShaderModule vertex = VK_NULL_HANDLE, fragment = VK_NULL_HANDLE, layered = VK_NULL_HANDLE,
                   layeredVertex = VK_NULL_HANDLE;
    try {
        vertex = backend.createShaderModule(readBinaryFile(context.shaderDirectory + "/background.vert.spv"));
        fragment = backend.createShaderModule(
            readBinaryFile(context.shaderDirectory + (context.rasterizationSamples != VK_SAMPLE_COUNT_1_BIT
                                                          ? "/view_fog_surface_samples.frag.spv"
                                                          : "/view_fog_surface.frag.spv")));
        auto desc = base;
        desc.vertexShader = vertex;
        desc.fragmentShader = fragment;
        desc.vertexStride = 0;
        desc.vertexBindings.clear();
        desc.vertexAttributes.clear();
        desc.vertexSpecialization = {};
        desc.depthTest = desc.depthWrite = false;
        desc.cullMode = VK_CULL_MODE_NONE;
        desc.alphaBlend = true;
        desc.premultipliedAlpha = true;
        desc.colorWriteMasks.assign(desc.colorAttachmentCount, 0);
        desc.colorWriteMasks[0] =
            VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT;
        for (unsigned pass = 0; pass < 2; ++pass) {
            desc.fragmentSpecialization = {{0, pass}};
            desc.primaryColorBlend = pass ? rhi::PrimaryColorBlend::Additive : rhi::PrimaryColorBlend::Multiply;
            surface[pass] = backend.createGraphicsPipeline(desc);
        }
        bool needed[2][2]{};
        const auto inspect = [&](const LoadedAsset &asset) {
            for (const auto &material : asset.materials) {
                const auto &p = material.unlitTextureLayers;
                if (p.present && p.fogMode == UnlitTextureLayers::FogMode::Scene &&
                    material.alphaMode == AssetAlphaMode::Blend)
                    needed[p.composite == UnlitTextureLayers::Composite::Additive]
                          [p.useVertexColor && !asset.vertexColors.empty()] = true;
            }
        };
        inspect(primary);
        for (const auto &asset : additional)
            inspect(asset->asset);
        if (needed[0][0] || needed[0][1] || needed[1][0] || needed[1][1]) {
            const auto file =
                sceneFragmentVariant(indexed ? "/mesh_fog_bindless.frag.spv" : "/mesh_fog.frag.spv",
                                     context.rasterizationSamples != VK_SAMPLE_COUNT_1_BIT, false, false);
            layered = backend.createShaderModule(readBinaryFile(context.shaderDirectory + file));
            // Unlit fog layers do not consume the object-shadow varying.
            layeredVertex = backend.createShaderModule(readBinaryFile(
                context.shaderDirectory + (computeSkinning ? "/mesh_compute.vert.spv" : "/mesh.vert.spv")));
            for (unsigned additive = 0; additive < 2; ++additive)
                for (unsigned color = 0; color < 2; ++color)
                    if (needed[additive][color]) {
                        auto material = base;
                        material.vertexShader = layeredVertex;
                        material.fragmentShader = layered;
                        material.alphaBlend = true;
                        material.depthWrite = false;
                        material.primaryColorBlend =
                            additive ? rhi::PrimaryColorBlend::Additive : rhi::PrimaryColorBlend::Alpha;
                        if (additive && context.displayMaskEnabled) {
                            material.colorWriteMasks.assign(material.colorAttachmentCount, 0xf);
                            material.colorWriteMasks[2] = 0;
                        }
                        material.vertexBindings[1].stride = color ? sizeof(std::array<float, 4>) : 0;
                        for (unsigned facing = 0; facing < 4; ++facing) {
                            material.frontFace =
                                (facing & 1U) ? VK_FRONT_FACE_CLOCKWISE : VK_FRONT_FACE_COUNTER_CLOCKWISE;
                            material.cullMode = facing >= 2 || !context.faceCullingEnabled
                                                    ? VK_CULL_MODE_NONE
                                                    : VK_CULL_MODE_BACK_BIT;
                            materials[additive][color][facing] = owner.sampling_.createMaterialDepthPipeline(material);
                        }
                    }
        }
    } catch (...) {
        if (vertex)
            backend.destroyShaderModule(vertex);
        if (fragment)
            backend.destroyShaderModule(fragment);
        if (layered)
            backend.destroyShaderModule(layered);
        if (layeredVertex)
            backend.destroyShaderModule(layeredVertex);
        releasePipelines();
        throw;
    }
    backend.destroyShaderModule(vertex);
    backend.destroyShaderModule(fragment);
    if (layered)
        backend.destroyShaderModule(layered);
    if (layeredVertex)
        backend.destroyShaderModule(layeredVertex);
}

void CharacterSceneRenderer::ViewFogFeature::update(unsigned frame, const CameraViewDescriptor &camera,
                                                    std::array<std::uint32_t, 2> extent,
                                                    float projectionAspect, bool ownerVisible) {
    const auto current = gpu.updateFrame(frame, camera, extent, ownerVisible, projectionAspect);
    if (current != match)
        RuntimeDiagnostics::instance().info("render", "View fog: " + std::string(fogViewMatchName(current)));
    match = current;
}

VkPipeline CharacterSceneRenderer::ViewFogFeature::materialPipeline(bool additive, bool color,
                                                                    unsigned facing) const {
    return materials[additive][color][facing];
}

void CharacterSceneRenderer::ViewFogFeature::record(rhi::ICommandRecorder &commands, VkPipelineLayout layout,
                                                    VkDescriptorSet descriptor,
                                                    SceneSubmissionCounters *counters) const {
    commands.bindDescriptorSet(layout, descriptor);
    if (counters)
        ++counters->descriptorSetBinds;
    for (const auto pipeline : surface) {
        commands.bindPipeline(pipeline);
        commands.draw(3);
        if (counters) {
            ++counters->pipelineBinds;
            ++counters->drawCalls;
        }
    }
}
void CharacterSceneRenderer::ViewFogFeature::declarePasses(RenderGraph &graph, const SceneGraphResources &,
                                                           const RenderContext &context,
                                                           RenderGraphBlackboard &board) {
    CharacterFogOutputs output;

    const auto &buffer = gpu.parameters(context.currentFrame);
    rhi::BufferBarrierDesc initial{};
    initial.buffer = buffer.buffer;
    initial.size = buffer.size;
    initial.dstStageMask = VK_PIPELINE_STAGE_HOST_BIT;
    initial.dstAccessMask = VK_ACCESS_HOST_WRITE_BIT;
    output.parameters = graph.importBuffer("character-view-fog-v1", initial);
    if (match != FogViewMatch::Disabled)
        output.volume = gpu.addGenerationPass(graph, context.currentFrame, *output.parameters);

    board.publish(characterFog, output);
}
} // namespace azurerender
