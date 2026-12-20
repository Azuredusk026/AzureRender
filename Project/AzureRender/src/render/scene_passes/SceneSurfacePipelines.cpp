#include "render/scene_passes/ScenePipelineRegistry.hpp"

#include "diagnostics/RuntimeDiagnostics.hpp"
#include "render/StrictFragmentShader.hpp"
#include "render/scene_passes/SceneSurfaceDemand.hpp"
#include "resources/BinaryFile.hpp"
#include "rhi/VulkanRhi.hpp"

#include <array>
#include <optional>
#include <stdexcept>

namespace azurerender {
namespace {

using Description = ScenePipelineRegistry::Description;
constexpr auto colorStride = sizeof(std::array<float, 4>);

bool readOnlyDepth(const Description& desc) {
    return desc.depthTest && !desc.depthWrite && !desc.depthBias && !desc.stencil
        && desc.rasterizationSamples == VK_SAMPLE_COUNT_1_BIT;
}

void additiveBlend(Description& desc, bool displayMask) {
    desc.primaryColorBlend = rhi::PrimaryColorBlend::Additive;
    if (displayMask) {
        desc.colorWriteMasks.assign(desc.colorAttachmentCount, 0xf);
        desc.colorWriteMasks[2] = 0;
    }
}

void setStencil(Description& pipeline, const SceneSurfaceDemand::Stencil& key) {
    constexpr std::array compares{
        VK_COMPARE_OP_NEVER, VK_COMPARE_OP_LESS, VK_COMPARE_OP_EQUAL, VK_COMPARE_OP_LESS_OR_EQUAL,
        VK_COMPARE_OP_GREATER, VK_COMPARE_OP_NOT_EQUAL, VK_COMPARE_OP_GREATER_OR_EQUAL, VK_COMPARE_OP_ALWAYS};
    constexpr std::array operations{
        VK_STENCIL_OP_KEEP, VK_STENCIL_OP_ZERO, VK_STENCIL_OP_REPLACE, VK_STENCIL_OP_INCREMENT_AND_CLAMP,
        VK_STENCIL_OP_DECREMENT_AND_CLAMP, VK_STENCIL_OP_INVERT, VK_STENCIL_OP_INCREMENT_AND_WRAP,
        VK_STENCIL_OP_DECREMENT_AND_WRAP};
    constexpr std::array depths{VK_COMPARE_OP_LESS, VK_COMPARE_OP_LESS_OR_EQUAL, VK_COMPARE_OP_ALWAYS};

    const auto& state = key.state;
    pipeline.stencil = VkStencilOpState{
        operations.at(static_cast<unsigned>(state.fail)), operations.at(static_cast<unsigned>(state.pass)),
        operations.at(static_cast<unsigned>(state.depthFail)), compares.at(static_cast<unsigned>(state.compare)),
        state.readMask, state.writeMask, state.reference};
    pipeline.depthTest = true;
    pipeline.depthWrite = state.depthWrite;
    pipeline.depthCompare = depths.at(static_cast<unsigned>(state.depthCompare));
    if (key.additive) pipeline.primaryColorBlend = rhi::PrimaryColorBlend::Additive;
    if (key.vertexColor) pipeline.vertexBindings[1].stride = colorStride;
}

} // namespace

void ScenePipelineRegistry::createStencil(Surfaces& output, const Description& base,
                                          const SceneSurfaceDemand& demand, bool supported) const {
    if (demand.stencils.empty()) return;
    if (!supported) {
        RuntimeDiagnostics::instance().print("render",
            "Material stencil draws require a depth-stencil scene target. Enable materialStencil in the project.");
        return;
    }
    if (demand.stencils.size() > SceneSurfaceDemand::maxStencilVariants)
        throw std::runtime_error("Material stencil pipeline budget exceeded");
    output.ordered.reserve(demand.stencils.size());
    for (const auto& key : demand.stencils) {
        auto desc = base;
        setStencil(desc, key);
        auto& entry = output.ordered.emplace_back(ScenePipelineResources::Stencil{key.state, key.additive, key.vertexColor});
        createFacing(entry.facing, desc);
    }
}

void ScenePipelineRegistry::createEarlyBlend(const Facing& reference, const Description& base,
                                             const SceneSurfaceDemand& demand, bool strict, bool lit) const {
    const auto path = sceneFragmentVariant(materialPath_, false, false, false, lit, false, true);
    auto code = readBinaryFile(path);
    if (strict) code = prepareStrictFragmentShader(code);
    const rhi::ScopedShaderModule module(backend_, code);
    auto desc = base;
    desc.fragmentShader = module.get();
    if (lit) desc.fragmentSpecialization.clear();
    for (unsigned facing = 0; facing < reference.size(); ++facing) {
        const auto pipeline = lit ? sampling_.lightingVariant(reference[facing]) : reference[facing];
        if (lit && !pipeline) continue;
        setFacing(desc, facing);
        sampling_.prepareReadOnlyDepth(pipeline, desc, !lit && demand.refraction[facing / 2]);
    }
}

void ScenePipelineRegistry::createBlend(Surfaces& output, Description desc, const SceneSurfaceDemand& demand) const {
    const auto* vulkan = dynamic_cast<const rhi::VulkanRhi*>(&backend_);
    std::optional<rhi::ScopedShaderModule> strict;
    if ((demand.blend || demand.vertexColorBlend) && vulkan && vulkan->supportsShaderFloatControls2()
        && !sampling_.needsBlend() && !sampling_.needsCoverage() && !sampling_.needsUv()) {
        if (!demand.blendClass) throw std::logic_error("Blend pipeline requires a material class");
        // Fold only shared asset features. View sampling and draw opacity stay dynamic.
        strict.emplace(backend_, prepareStrictFragmentShader(readBinaryFile(materialPath_)));
        desc.fragmentShader = strict->get();
        const auto policy = fixedMaterialFeatures(demand.blendIntersection, demand.blendUnion);
        desc.fragmentSpecialization = {{1, *demand.blendClass}, {2, policy.fixedMask}, {3, policy.fixedValue}};
        RuntimeDiagnostics::instance().info("render", "Ordinary alpha blend: strict float32 arithmetic");
    }
    if (demand.blend) createFacing(output.blend, desc);
    if (demand.vertexColorBlend) {
        auto colored = desc;
        colored.vertexBindings[1].stride = colorStride;
        createFacing(output.vertexColorBlend, colored);
    }
    if (!readOnlyDepth(desc) || desc.depthCompare != VK_COMPARE_OP_LESS) return;
    if (demand.earlyReadOnly) createEarlyBlend(output.blend, desc, demand, strict.has_value(), false);
    if (demand.earlyLit && sampling_.needsBlend()) createEarlyBlend(output.blend, desc, demand, false, true);
}

// These programs already implement their own layer policy. They bypass the
// material specialization cache, but use the same four facing indices.
void ScenePipelineRegistry::createRawFacing(Facing& output, Description desc) const {
    for (unsigned facing = 0; facing < output.size(); ++facing) {
        setFacing(desc, facing);
        output[facing] = backend_.createGraphicsPipeline(desc);
    }
}

void ScenePipelineRegistry::createTransparency(Surfaces& output, const Description& base,
                                                const SceneSurfaceDemand& demand, VkRenderPass history) const {
    createBlend(output, base, demand);
    const bool early = readOnlyDepth(base) && !demand.earlyUnlit.empty();
    const bool projectedHistory = history && !demand.history.empty();
    // Neither raw fragment program consumes the object-shadow index. Share one
    // matching vertex module for both, preserving projection and skinning.
    std::optional<rhi::ScopedShaderModule> plainVertex;
    if (programs_.objectShadows && (early || projectedHistory))
        plainVertex.emplace(backend_, sampling_.readReferenceVertexProgram(meshVertexPath("mesh")));
    const auto vertex = plainVertex ? plainVertex->get() : base.vertexShader;
    if (early) {
        const auto path = programs_.indexed ? "/unlit_blend_early_bindless.frag.spv" : "/unlit_blend_early.frag.spv";
        const rhi::ScopedShaderModule shader(backend_, readBinaryFile(programs_.directory + path));
        for (const auto& [add, inclusive, color] : demand.earlyUnlit) {
            auto desc = base;
            desc.vertexShader = vertex;
            desc.fragmentShader = shader.get();
            desc.depthCompare = inclusive ? VK_COMPARE_OP_LESS_OR_EQUAL : VK_COMPARE_OP_LESS;
            if (add) additiveBlend(desc, raster_.displayMask);
            if (color) desc.vertexBindings[1].stride = colorStride;
            createRawFacing(output.unlitEarly[add][inclusive][color], std::move(desc));
        }
    }
    if (projectedHistory) {
        const auto path = programs_.indexed ? "/character_projected_history_bindless.frag.spv"
                                            : "/character_projected_history.frag.spv";
        const rhi::ScopedShaderModule shader(backend_, readBinaryFile(programs_.directory + path));
        auto layer = base;
        layer.vertexShader = vertex;
        layer.fragmentShader = shader.get();
        layer.renderPass = history;
        layer.colorAttachmentCount = 1;
        layer.colorWriteMasks = {0xf};
        layer.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
        layer.minSampleShading = 0.F;
        for (const auto& [inclusive, color] : demand.history) {
            layer.depthCompare = inclusive ? VK_COMPARE_OP_LESS_OR_EQUAL : VK_COMPARE_OP_LESS;
            layer.vertexBindings[1].stride = color ? colorStride : 0;
            createRawFacing(output.history[inclusive][color], layer);
        }
    }
    if (demand.additive) {
        auto additive = base;
        additiveBlend(additive, raster_.displayMask);
        createFacing(output.additive, additive);
        if (demand.vertexColorAdditive) {
            additive.vertexBindings[1].stride = colorStride;
            createFacing(output.vertexColorAdditive, additive);
        }
    }
}

void ScenePipelineRegistry::createComposites(Surfaces& output, const Description& base,
                                              const SceneSurfaceDemand& demand) const {
    const bool depth = raster_.depthTest && demand.multiplyDepth;
    if (demand.multiply || depth) {
        auto multiply = base;
        multiply.primaryColorBlend = rhi::PrimaryColorBlend::Multiply;
        multiply.depthCompare = VK_COMPARE_OP_LESS_OR_EQUAL;
        multiply.cullMode = raster_.faceCulling ? VK_CULL_MODE_BACK_BIT : VK_CULL_MODE_NONE;
        if (demand.multiply) createFacing(output.multiply, multiply);
        if (depth) {
            multiply.depthWrite = true;
            multiply.colorWriteMasks.assign(multiply.colorAttachmentCount, 0);
            createFacing(output.multiplyDepth, multiply);
        }
    }
    if (demand.sceneTint) {
        auto tint = base;
        for (unsigned side = 0; side < output.tint.size(); ++side) {
            tint.frontFace = side ? VK_FRONT_FACE_CLOCKWISE : VK_FRONT_FACE_COUNTER_CLOCKWISE;
            output.tint[side] = sampling_.createMaterialGraphicsPipeline(tint);
        }
    }
}

} // namespace azurerender
