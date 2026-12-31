include(RhiContracts.cmake)

add_library(AzureRhi STATIC
    GpuAllocator.cpp
    NullRhi.cpp
    PipelineInspection.cpp
    PipelineCacheStore.cpp
    VulkanPipelineCache.cpp
    UploadRingBuffer.cpp
    VulkanRhi.cpp
    VulkanTextureUpload.cpp
    VulkanLocalReadPass.cpp
    VulkanDepthReadback.cpp
    VulkanImageViews.cpp
    VulkanMemoryAllocatorImpl.cpp
)
target_link_libraries(AzureRhi PUBLIC AzureRhiContracts Vulkan::Vulkan GPUOpen::VulkanMemoryAllocator nlohmann_json::nlohmann_json)
