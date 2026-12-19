add_library(AzureRhi STATIC
    GpuAllocator.cpp
    NullRhi.cpp
    PipelineInspection.cpp
    PipelineCacheStore.cpp
    VulkanPipelineCache.cpp
    UploadRingBuffer.cpp
    VulkanRhi.cpp
    VulkanLocalReadPass.cpp
    VulkanDepthReadback.cpp
    VulkanImageViews.cpp
    VulkanMemoryAllocatorImpl.cpp
)
target_include_directories(AzureRhi PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/..")
target_link_libraries(AzureRhi PUBLIC Vulkan::Vulkan GPUOpen::VulkanMemoryAllocator nlohmann_json::nlohmann_json)
