#pragma once
#include "render/RenderDeviceContext.hpp"
#include "rhi/IGpuAllocator.hpp"

namespace azurerender::mesh {
// Valid static bindings for shaders with a disabled image or buffer input.
// No camera, atlas or producer is allocated for an unused slot.
struct MaterialFallbacks {
    rhi::GpuImage storage{};
    VkImageView storageView{};
    rhi::GpuBuffer emptyBounds{};

    void initialize(const RenderDeviceContext&, bool needsBounds);
    void reset(const RenderDeviceContext&) noexcept;
};
} // namespace azurerender::mesh
