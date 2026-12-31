#pragma once

#include "rhi/IGpuAllocator.hpp"

#include <cstddef>
#include <memory>

namespace azurerender::rhi {

// Optional RHI capability. Only the loading owner may record, submit and poll.
// Finish one image before starting the next. Append ascending, tightly packed
// RGBA8 slices (the complete mip chain or just the base for GPU generation).
// Keep all destination images alive through completion or batch destruction.
class ITextureUploadBatch {
public:
    virtual ~ITextureUploadBatch() = default;
    virtual bool ready() = 0;
    virtual void append(const GpuImage& image, const std::uint8_t* data, std::size_t offset,
                        std::size_t bytes, std::size_t total) = 0;
    virtual void submit() = 0;
};

class ITextureUploadDevice {
public:
    virtual ~ITextureUploadDevice() = default;
    virtual std::unique_ptr<ITextureUploadBatch> textureUploadBatch(std::size_t frameBytes) = 0;
};
} // namespace azurerender::rhi
