#include "app/DisplayPipelines.hpp"

#include "app/HudGeometry.hpp"
#include "render/FullscreenTriangle.hpp"
#include "resources/BinaryFile.hpp"
#include "rhi/ScopedShaderModule.hpp"

#include <cstddef>
#include <stdexcept>

namespace azurerender {
namespace {

VkPipeline createHud(rhi::IRhi& backend, const std::filesystem::path& directory,
                     VkPipelineLayout layout, VkRenderPass output) {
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
    : backend_(backend) {
    if (!targets.descriptors || !targets.grade || !targets.output)
        throw std::invalid_argument("Display pipelines need a descriptor layout and both render passes");

    try {
        const rhi::PushConstantRangeDesc push{VK_SHADER_STAGE_FRAGMENT_BIT, sizeof(PostProcessPushConstants)};
        postLayout_ = backend_.createPipelineLayout(targets.descriptors, &push);
        hudLayout_ = backend_.createPipelineLayout(VK_NULL_HANDLE, nullptr);

        const FullscreenTriangle triangle(backend_, directory);
        grade_ = triangle.create(targets.showcase ? "inner_outline_showcase.frag.spv" : "inner_outline.frag.spv",
                                 FullscreenTriangle::target(postLayout_, targets.grade));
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

void DisplayPipelines::release() noexcept {
    if (noise_) backend_.destroyPipeline(noise_);
    if (hud_) backend_.destroyPipeline(hud_);
    if (grade_) backend_.destroyPipeline(grade_);
    if (hudLayout_) backend_.destroyPipelineLayout(hudLayout_);
    if (postLayout_) backend_.destroyPipelineLayout(postLayout_);
}

} // namespace azurerender
