#pragma once

#include "rhi/Rhi.hpp"

#include <utility>

namespace azurerender::rhi {

// Owns only modules created from bytecode. Cached handles stay with their cache.
// The backend must outlive the module and all jobs using its borrowed handle.
class ScopedShaderModule final {
public:
    ScopedShaderModule(IRhi& backend, const std::vector<char>& code)
        : backend_(backend), module_(backend.createShaderModule(code)) {}

    ScopedShaderModule(const ScopedShaderModule&) = delete;
    ScopedShaderModule& operator=(const ScopedShaderModule&) = delete;
    ScopedShaderModule(ScopedShaderModule&& other) noexcept
        : backend_(other.backend_), module_(std::exchange(other.module_, VK_NULL_HANDLE)) {}

    ~ScopedShaderModule() {
        if (module_) backend_.destroyShaderModule(module_);
    }

    [[nodiscard]] VkShaderModule get() const noexcept { return module_; }

private:
    IRhi& backend_;
    VkShaderModule module_;
};

} // namespace azurerender::rhi
