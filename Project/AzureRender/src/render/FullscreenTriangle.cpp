#include "render/FullscreenTriangle.hpp"
#include "resources/BinaryFile.hpp"

#include <utility>

namespace azurerender {

FullscreenTriangle::FullscreenTriangle(rhi::IRhi& backend, std::filesystem::path directory)
    : backend_(backend), directory_(std::move(directory)),
      vertex_(backend, readBinaryFile((directory_ / "fullscreen_triangle.vert.spv").u8string())) {}

rhi::GraphicsPipelineDesc FullscreenTriangle::target(
    VkPipelineLayout layout, VkRenderPass pass, std::uint32_t colorAttachments) {
    rhi::GraphicsPipelineDesc desc;
    desc.layout = layout;
    desc.renderPass = pass;
    desc.colorAttachmentCount = colorAttachments;
    desc.cullMode = VK_CULL_MODE_NONE;
    desc.depthTest = desc.depthWrite = false;
    return desc;
}

VkPipeline FullscreenTriangle::create(const std::filesystem::path& fragment,
                                      rhi::GraphicsPipelineDesc description) const {
    const rhi::ScopedShaderModule shader(backend_, readBinaryFile((directory_ / fragment).u8string()));
    description.vertexShader = vertex_.get();
    description.fragmentShader = shader.get();
    return backend_.createGraphicsPipeline(description);
}

} // namespace azurerender
