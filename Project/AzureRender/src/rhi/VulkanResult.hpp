#pragma once
#include <vulkan/vulkan.h>
#include <stdexcept>
#include <string>
namespace azurerender::rhi {
inline void vkCheck(const VkResult result, const char* operation) {
    if (result != VK_SUCCESS) {
        throw std::runtime_error(
            std::string(operation) + " failed with VkResult "
            + std::to_string(result));
    }
}
}
