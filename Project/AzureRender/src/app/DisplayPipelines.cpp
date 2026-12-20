#include "app/DisplayPipelines.hpp"

#include "app/HudGeometry.hpp"
#include "render/FullscreenTriangle.hpp"
#include "render/RenderSettings.hpp"
#include "resources/BinaryFile.hpp"
#include "rhi/ScopedShaderModule.hpp"

#include <Imath/half.h>
#include <array>
#include <cstddef>
#include <stdexcept>

namespace azurerender {
namespace {

// Mirrors OutlineParameters in inner_outline.frag. Its last word is decoded with uintBitsToFloat.
struct PostProcessPushConstants {
    float strength, depthThreshold, normalThreshold, diagnosticView;
    float exposureEv;
    std::uint32_t gradeFlags;
    float bloomStrength;
    std::uint32_t sourceJitterPixels;
    std::array<float, 4> outlineColor, gradeParameters, gradeTint;
    std::array<float, 3> sampling;
    std::uint32_t lensDispersion;
    std::array<float, 4> colorGradingLut;
    std::array<std::uint32_t, 3> liftGamma;
    float vignetteOuter;
};
static_assert(sizeof(PostProcessPushConstants) == 128);
static_assert(offsetof(PostProcessPushConstants, lensDispersion) == 92);
static_assert(offsetof(PostProcessPushConstants, vignetteOuter) == 124);

std::uint32_t packHalf2(float low, float high) noexcept {
    return Imath::half(low).bits() | (std::uint32_t{Imath::half(high).bits()} << 16U);
}

VkPipeline createHud(rhi::IRhi& backend, const std::filesystem::path& directory, VkPipelineLayout layout,
                     VkRenderPass output) {
    const rhi::ScopedShaderModule vertex(backend, readBinaryFile((directory / "hud.vert.spv").u8string()));
    const rhi::ScopedShaderModule fragment(backend, readBinaryFile((directory / "hud.frag.spv").u8string()));
    auto desc = FullscreenTriangle::target(layout, output);
    desc.vertexShader = vertex.get();
    desc.fragmentShader = fragment.get();
    desc.vertexStride = sizeof(HudVertex);
    desc.vertexAttributes = {
        {0, VK_FORMAT_R32G32_SFLOAT, offsetof(HudVertex, position)},
        {1, VK_FORMAT_R8G8B8A8_UNORM, offsetof(HudVertex, color)},
    };
    desc.alphaBlend = true;
    return backend.createGraphicsPipeline(desc);
}

} // namespace

DisplayPipelines::DisplayPipelines(rhi::IRhi& backend, const std::filesystem::path& directory, Targets targets)
    : backend_(backend), bloomPyramid_(targets.bloomPyramid) {
    if (!targets.descriptors || !targets.grade || !targets.output)
        throw std::invalid_argument("Display pipelines need a descriptor layout and both render passes");

    try {
        const rhi::PushConstantRangeDesc push{VK_SHADER_STAGE_FRAGMENT_BIT, sizeof(PostProcessPushConstants)};
        postLayout_ = backend_.createPipelineLayout(targets.descriptors, &push);
        hudLayout_ = backend_.createPipelineLayout(VK_NULL_HANDLE, nullptr);

        const FullscreenTriangle triangle(backend_, directory);
        auto grade = FullscreenTriangle::target(postLayout_, targets.grade);
        if (targets.bloomPyramid) grade.fragmentSpecialization = {{0, VK_TRUE}};
        grade_ = triangle.create(targets.showcase ? "inner_outline_showcase.frag.spv" : "inner_outline.frag.spv",
                                 grade);
        hud_ = createHud(backend_, directory, hudLayout_, targets.output);
        auto noise = FullscreenTriangle::target(postLayout_, targets.output);
        noise.alphaBlend = true;
        noise_ = triangle.create("monochrome_screen_noise.frag.spv", noise);
    } catch (...) {
        release();
        throw;
    }
}

DisplayPipelines::~DisplayPipelines() { release(); }

void DisplayPipelines::recordGrade(rhi::ICommandRecorder& commands, VkDescriptorSet scene,
                                   const RenderSettings& settings, Grade options) const {
    const auto& outline = settings.outline;
    const auto& grade = settings.grade;
    const auto& bloom = settings.bloom;
    const bool outlineOnly = settings.diagnosticView == 2;
    if (options.bloomLevels > 6U || options.bloomSpread > 255U ||
        (options.bloomLevels && !bloomPyramid_))
        throw std::invalid_argument("Invalid display bloom inputs");
    // Bits 2..4 select the mip count and 8..15 hold the spread fraction.
    const auto pyramid = bloom.enabled && options.bloom != Bloom::Disabled && options.bloomLevels
        ? (options.bloomLevels << 2U) | (options.bloomSpread << 8U) : 0U;
    const PostProcessPushConstants values{
        outlineOnly ? 1.F : (settings.innerOutlineEnabled ? outline.strength : 0.F),
        outline.depthThreshold,
        outline.normalThreshold,
        static_cast<float>(settings.diagnosticView),
        grade.exposureEv,
        (grade.toneMappingEnabled ? 1U : 0U) | (options.bloom == Bloom::Isolated ? 2U : 0U) | pyramid,
        bloom.enabled && options.bloom != Bloom::Disabled ? bloom.strength : 0.F,
        packHalf2(grade.sourceJitterPixels[0], grade.sourceJitterPixels[1]),
        {outline.color[0], outline.color[1], outline.color[2], grade.vignetteStrength},
        {grade.saturation, grade.contrast, bloom.threshold, options.displayMask},
        {grade.tint[0], grade.tint[1], grade.tint[2], grade.vignetteInner},
        {static_cast<float>(settings.antiAliasing), settings.cameraNear, settings.cameraFar},
        packHalf2(grade.lensDispersion[0], grade.lensDispersion[1]),
        {grade.lut.asset.empty() ? 0.F : static_cast<float>(options.lutDimension), grade.lut.exposureMultiplier,
         static_cast<float>(options.lutDomain), options.encodeSrgb ? 1.F : 0.F},
        {packHalf2(grade.lift[0], grade.gamma[0]), packHalf2(grade.lift[1], grade.gamma[1]),
         packHalf2(grade.lift[2], grade.gamma[2])},
        grade.vignetteOuter,
    };
    commands.bindPipeline(grade_);
    commands.bindDescriptorSet(postLayout_, scene);
    commands.pushConstants(postLayout_, VK_SHADER_STAGE_FRAGMENT_BIT, 0, &values, sizeof(values));
    commands.draw(3);
}

void DisplayPipelines::recordNoise(rhi::ICommandRecorder& commands, float opacity, float seconds,
                                   VkExtent2D extent) const {
    const std::array<float, 4> values{opacity, seconds, static_cast<float>(extent.width),
                                      static_cast<float>(extent.height)};
    commands.bindPipeline(noise_);
    commands.pushConstants(postLayout_, VK_SHADER_STAGE_FRAGMENT_BIT, 0, values.data(), sizeof(values));
    commands.draw(3);
}

void DisplayPipelines::recordHud(rhi::ICommandRecorder& commands, VkBuffer vertices, VkDeviceSize offset,
                                 std::uint32_t count) const {
    commands.bindPipeline(hud_);
    commands.bindVertexBuffer(vertices, offset);
    commands.draw(count);
}

void DisplayPipelines::release() noexcept {
    if (noise_) backend_.destroyPipeline(noise_);
    if (hud_) backend_.destroyPipeline(hud_);
    if (grade_) backend_.destroyPipeline(grade_);
    if (hudLayout_) backend_.destroyPipelineLayout(hudLayout_);
    if (postLayout_) backend_.destroyPipelineLayout(postLayout_);
}

} // namespace azurerender
