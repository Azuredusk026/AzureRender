#include "scenes/mesh/MaterialFallbacks.hpp"
#include "rhi/Rhi.hpp"
#include <cstring>
#include <stdexcept>

namespace azurerender::mesh {
void MaterialFallbacks::initialize(const RenderDeviceContext& device, bool needsBounds) {
    if (storage.image) throw std::logic_error("Material bindings are already open");
    try {
        if (needsBounds) {
            emptyBounds = device.allocator->createBuffer(16, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, true);
            std::memset(emptyBounds.mapped, 0, 16);
            device.allocator->flush(emptyBounds, 0, 16);
        }
        constexpr auto format = VK_FORMAT_R32G32B32A32_SFLOAT;
        storage = device.allocator->createImage2D(1, 1, format,
                                                  VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT);
        device.rhi->executeOneShot([image = storage.image](rhi::ICommandRecorder& commands) {
            commands.imageBarrier({image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1,
                                   VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0,
                                   VK_ACCESS_TRANSFER_WRITE_BIT});
            commands.clearColorImage(image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, {});
            commands.imageBarrier({image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_GENERAL, 1,
                                   VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                                   VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT});
        });
        storageView = device.rhi->createImageView(storage.image, format, VK_IMAGE_ASPECT_COLOR_BIT, 1);
    } catch (...) {
        reset(device);
        throw;
    }
}

void MaterialFallbacks::reset(const RenderDeviceContext& device) noexcept {
    if (storageView) device.rhi->destroyImageView(storageView);
    storageView = VK_NULL_HANDLE;
    device.allocator->destroyImage(storage);
    device.allocator->destroyBuffer(emptyBounds);
}
} // namespace azurerender::mesh
