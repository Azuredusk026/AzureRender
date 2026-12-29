#include "DisplayPipelines.hpp"

#include "DisplayGeometry.hpp"
#include "render/BloomPyramid.hpp"
#include "render/DisplayChroma.hpp"
#include "render/FullscreenTriangle.hpp"
#include "render/RenderSettings.hpp"
#include "resources/BinaryFile.hpp"
#include "rhi/ScopedShaderModule.hpp"

#include <Imath/half.h>
#include <algorithm>
#include <array>
#include <cmath>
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
    // Scene-linear cameras already resolved the display transform and
    // fractional coverage. Keep only spatial processing and the outline.
    static const GradeSettings identity = [] {
        GradeSettings g;
        g.toneMappingEnabled = false;
        return g;
    }();
    const auto& grade = options.sceneGraded ? identity : settings.grade;
    const auto& bloom = settings.bloom;
    const bool outlineOnly = settings.diagnosticView == 2;
    if (options.bloomLevels > 6U || options.bloomSpread > 255U ||
        (options.bloomLevels && !bloomPyramid_))
        throw std::invalid_argument("Invalid display bloom inputs");
    // Retain the 128-byte Vulkan minimum. Flags 0..1 = tone/isolation,
    // 2..4 = levels, 5 = Neutral, 6 = scatter override, 8..15 = spread,
    // 16..31 = display chroma (white balance and adaptive saturation).
    const auto scale = [](float v) { return static_cast<unsigned>(std::clamp(v, 0.F, 1.F) * 255.F + .5F); };
    const auto levels = bloom.enabled && options.bloom != Bloom::Disabled ? options.bloomLevels : 0U;
    const float scatter = bloom.scatter.value_or(levels ? options.bloomSpread / 255.F : 0.F);
    const auto spread = scale(bloomLevelSpread(scatter, levels, options.wideBloom));
    const auto flags = (grade.toneMappingEnabled ? 1U : 0U) | (options.bloom == Bloom::Isolated ? 2U : 0U) |
        (levels << 2U) | (grade.toneCurve == ToneCurve::Neutral ? 32U : 0U) | (bloom.scatter ? 64U : 0U) |
        (spread << 8U) | (packDisplayChroma(grade.whiteBalance, grade.vibrance) << 16U);
    // A float represents this 24-bit integer exactly. Defaults encode the AA mode alone.
    const auto sampling = settings.antiAliasing | (scale(bloom.softKnee) << 8U) |
                          (scale(1.F - grade.lutContribution) << 16U);
    const PostProcessPushConstants values{
        settings.innerOutlineEnabled ? (outlineOnly ? 1.F : outline.strength) : 0.F,
        outline.depthThreshold,
        outline.normalThreshold,
        static_cast<float>(settings.diagnosticView),
        grade.exposureEv,
        flags,
        bloom.enabled && options.bloom != Bloom::Disabled ? bloom.strength : 0.F,
        packHalf2(grade.sourceJitterPixels[0], grade.sourceJitterPixels[1]),
        {outline.color[0], outline.color[1], outline.color[2], grade.vignetteStrength},
        {grade.saturation, grade.contrast, bloom.threshold, options.sceneGraded ? 0.F : options.displayMask},
        {grade.tint[0], grade.tint[1], grade.tint[2], grade.vignetteInner},
        {static_cast<float>(sampling), settings.cameraNear, settings.cameraFar},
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
