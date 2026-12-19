#pragma once
#include <vulkan/vulkan.h>
#include <atomic>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>
#include <memory>
#include "Window.hpp"

namespace thesis {
struct Options {
    std::string path="traditional", gpu="NVIDIA", complexity="low";
    std::filesystem::path shaders, output, scene;
    std::string group="C";
    uint32_t pose=0, view=0;
    bool contour() const { return group=="C" || group=="D"; }
    uint32_t width=1920, height=1080, frames=1000, warmup=300;
    bool validation=false, present=false;
    std::string captureDll,capturePrefix;
};
struct Image { VkImage image{}; VkDeviceMemory memory{}; VkImageView view{}; VkFormat format{}; };
struct Buffer { VkBuffer buffer{}; VkDeviceMemory memory{}; VkDeviceSize size{}; };

class Benchmark {
public:
    explicit Benchmark(Options options): options(std::move(options)) {}
    ~Benchmark();
    void run();
    std::vector<uint8_t> preview(uint32_t pose, uint32_t view);
    std::string gpu() const { return properties.deviceName; }
private:
    Options options;
    VkInstance instance{};
    VkDebugUtilsMessengerEXT messenger{};
    VkPhysicalDevice physical{};
    VkPhysicalDeviceProperties properties{};
    VkDevice device{};
    VkQueue queue{};
    uint32_t queueFamily{}, timestampBits{}, vertexCount{};
    VkCommandPool commandPool{};
    VkCommandBuffer command{};
    VkFence fence{};
    VkQueryPool queries{};
    Image albedo, normal, depth, toon, output;
    Buffer vertices, readback, indexBuffer, staging;
    Image texture;
    VkDescriptorSet textureSet{};
    VkSampler colorSampler{};
    std::vector<uint32_t> batches;
    uint32_t poses=1, stride=0;
    void loadScene();
    std::vector<uint8_t> pixels();
    VkAttachmentStoreOp store(int i) const {
        return (i==0 && options.group!="D") || (i==1 && options.group=="A") || i==3 ?
            VK_ATTACHMENT_STORE_OP_DONT_CARE : VK_ATTACHMENT_STORE_OP_STORE;
    }
    VkSampler sampler{};
    VkDescriptorPool descriptorPool{};
    VkDescriptorSetLayout sampledLayout{}, inputLayout{};
    VkPipelineLayout sampledPipelineLayout{}, inputPipelineLayout{};
    VkDescriptorSet sampledSet{}, inputSet{}, contourSet{};
    VkRenderPass geometryPass{}, toonPass{}, contourPass{};
    VkFramebuffer geometryFramebuffer{}, toonFramebuffer{}, contourFramebuffer{};
    VkPipeline geometryPipeline{}, toonPipeline{}, contourPipeline{};
    PFN_vkCmdBeginRendering beginRendering{};
    PFN_vkCmdEndRendering endRendering{};
    PFN_vkCmdSetRenderingAttachmentLocationsKHR setLocations{};
    PFN_vkCmdSetRenderingInputAttachmentIndicesKHR setInputIndices{};
    std::vector<VkShaderModule> modules;
    std::vector<double> gpuMs, cpuMs;
    std::vector<double> presentationMs;
    std::unique_ptr<Window> window;
    std::atomic<uint32_t> errors{0}, warnings{0};
    uint64_t geometryDraws{}, toonDraws{}, contourDraws{}, nextSubpassCalls{}, beginRenderingCalls{};
    void initialize();
    uint32_t memoryType(uint32_t bits, VkMemoryPropertyFlags flags);
    void makeImage(Image& image, VkFormat format, VkImageUsageFlags usage, VkImageAspectFlags aspect, uint32_t side=0, uint32_t layers=1);
    void makeBuffer(Buffer& buffer, VkDeviceSize size, VkBufferUsageFlags usage);
    VkRenderPass makePass(const std::vector<Image*>& colors, Image* depthImage, VkImageLayout finalLayout);
    VkFramebuffer makeFramebuffer(VkRenderPass pass, const std::vector<Image*>& images);
    VkPipeline makePipeline(VkRenderPass pass, uint32_t subpass, const std::string& fragment,
                            bool geometry, uint32_t colorCount, bool dynamic=false);
    VkShaderModule shader(const std::string& name);
    void descriptors();
    void createPaths();
    void createSubpasses();
    void createDynamic();
    void recordDynamic();
    void record();
    void beginPass(VkRenderPass pass, VkFramebuffer framebuffer, uint32_t colorCount, bool hasDepth);
    void geometryDraw();
    void fullscreenDraw(VkPipeline pipeline, VkPipelineLayout layout, VkDescriptorSet set);
    void submit();
    void save();
    static VKAPI_ATTR VkBool32 VKAPI_CALL debug(VkDebugUtilsMessageSeverityFlagBitsEXT severity,
        VkDebugUtilsMessageTypeFlagsEXT, const VkDebugUtilsMessengerCallbackDataEXT* message, void* user);
};
}
