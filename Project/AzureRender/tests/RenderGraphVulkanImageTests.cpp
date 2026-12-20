#include "render/RenderGraph.hpp"
#include "render/TransientResourcePool.hpp"
#include "rhi/VulkanRhi.hpp"
#include "resources/BinaryFile.hpp"
#include <algorithm>
#include <iostream>
#include <stdexcept>

using namespace azurerender;

static void check(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}

struct VulkanDevice {
    VkInstance instance{};
    VkPhysicalDevice physical{};
    VkDevice device{};
    VkQueue queue{};
    VkCommandPool commands{};
    bool dynamicRendering = false;

    ~VulkanDevice() {
        if (device) {
            vkDeviceWaitIdle(device);
            if (commands) vkDestroyCommandPool(device, commands, nullptr);
            vkDestroyDevice(device, nullptr);
        }
        if (instance) vkDestroyInstance(instance, nullptr);
    }

    void open(bool useExtension) {
        VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
        std::uint32_t loaderVersion{};
        check(vkEnumerateInstanceVersion(&loaderVersion) == VK_SUCCESS, "Read loader version");
        app.apiVersion = std::min(loaderVersion, useExtension ? VK_API_VERSION_1_2 : VK_API_VERSION_1_3);
        VkInstanceCreateInfo instanceInfo{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
        instanceInfo.pApplicationInfo = &app;
        check(vkCreateInstance(&instanceInfo, nullptr, &instance) == VK_SUCCESS, "Create instance");
        std::uint32_t count = 0;
        check(vkEnumeratePhysicalDevices(instance, &count, nullptr) == VK_SUCCESS && count, "List devices");
        std::vector<VkPhysicalDevice> devices(count);
        check(vkEnumeratePhysicalDevices(instance, &count, devices.data()) == VK_SUCCESS, "Read devices");
        std::uint32_t family = 0;
        for (auto candidate : devices) {
            std::uint32_t families = 0;
            vkGetPhysicalDeviceQueueFamilyProperties(candidate, &families, nullptr);
            std::vector<VkQueueFamilyProperties> queues(families);
            vkGetPhysicalDeviceQueueFamilyProperties(candidate, &families, queues.data());
            const auto found = std::find_if(queues.begin(), queues.end(), [](const auto& q) {
                return q.queueCount && (q.queueFlags & VK_QUEUE_GRAPHICS_BIT);
            });
            if (found == queues.end()) continue;
            physical = candidate;
            family = static_cast<std::uint32_t>(found - queues.begin());
            VkPhysicalDeviceProperties properties{};
            vkGetPhysicalDeviceProperties(candidate, &properties);
            if (properties.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU) break;
        }
        check(physical != VK_NULL_HANDLE, "Find graphics device");
        VkPhysicalDeviceProperties properties{};
        vkGetPhysicalDeviceProperties(physical, &properties);
        std::cout << "device=" << properties.deviceName << " api=" << properties.apiVersion << '\n';
        const float priority = 1;
        VkDeviceQueueCreateInfo queueInfo{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
        queueInfo.queueFamilyIndex = family;
        queueInfo.queueCount = 1;
        queueInfo.pQueuePriorities = &priority;
        VkDeviceCreateInfo deviceInfo{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
        VkPhysicalDeviceDynamicRenderingFeatures feature{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DYNAMIC_RENDERING_FEATURES};
        const char* extension = VK_KHR_DYNAMIC_RENDERING_EXTENSION_NAME;
        bool extensionAvailable = false;
        if (useExtension) {
            std::uint32_t count = 0;
            check(vkEnumerateDeviceExtensionProperties(physical, nullptr, &count, nullptr) == VK_SUCCESS, "List extensions");
            std::vector<VkExtensionProperties> extensions(count);
            check(vkEnumerateDeviceExtensionProperties(physical, nullptr, &count, extensions.data()) == VK_SUCCESS, "Read extensions");
            extensionAvailable = std::any_of(extensions.begin(), extensions.end(), [&](const auto& entry) {
                return std::string(entry.extensionName) == extension;
            });
        }
        if (std::min(app.apiVersion, properties.apiVersion) >= VK_API_VERSION_1_3 || extensionAvailable) {
            VkPhysicalDeviceFeatures2 query{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
            query.pNext = &feature;
            vkGetPhysicalDeviceFeatures2(physical, &query);
            dynamicRendering = feature.dynamicRendering == VK_TRUE;
            if (dynamicRendering) {
                deviceInfo.pNext = &feature;
                if (extensionAvailable) {
                    deviceInfo.enabledExtensionCount = 1;
                    deviceInfo.ppEnabledExtensionNames = &extension;
                }
            }
        }
        deviceInfo.queueCreateInfoCount = 1;
        deviceInfo.pQueueCreateInfos = &queueInfo;
        check(vkCreateDevice(physical, &deviceInfo, nullptr, &device) == VK_SUCCESS, "Create device");
        vkGetDeviceQueue(device, family, 0, &queue);
        VkCommandPoolCreateInfo poolInfo{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
        poolInfo.queueFamilyIndex = family;
        check(vkCreateCommandPool(device, &poolInfo, nullptr, &commands) == VK_SUCCESS, "Create command pool");
    }
};

static void verify(rhi::VulkanRhi& backend, const VkImageCreateInfo& info, VkImageViewType type) {
    auto& allocator = backend.allocator();
    TransientResourcePool pool(allocator);
    RenderGraph graph;
    const auto id = graph.createTransientImage("image", info);
    graph.use(graph.addPass("transfer"), id, RenderGraphUsage::TransferDst, true);
    graph.use(graph.addPass("sample"), id, RenderGraphUsage::Sampled, false);
    std::string error;
    check(graph.compile(error), "Compile transfer and sample");
    graph.realizeResources(pool, 2);
    const auto view = backend.createImageView(graph.image(id), info.format, VK_IMAGE_ASPECT_COLOR_BIT,
                                              info.mipLevels, 0, type, info.arrayLayers);
    try {
        pool.retireFrame(1);
        pool.trim();
        check(allocator.statistics().liveImages == 1 && view != VK_NULL_HANDLE, "Preserve in-flight image");
        backend.executeOneShot([&](rhi::ICommandRecorder& recorder) { graph.execute(&recorder); });
    } catch (...) {
        backend.destroyImageView(view);
        throw;
    }
    backend.destroyImageView(view);
    pool.retireFrame(2);
    pool.trim();
    check(allocator.statistics().liveImages == 0, "Release image after one-shot fence");
    std::cout << "view=" << type << " depth=" << info.extent.depth << " layers=" << info.arrayLayers
              << " released\n";
}

static void verifyImageAliases(rhi::VulkanRhi& backend, VkImageCreateInfo info) {
    TransientResourcePool pool(backend.allocator());
    RenderGraph graph;
    const auto first = graph.createTransientImage("first", info);
    const auto kept = graph.createTransientImage("keep", info);
    const auto next = graph.createTransientImage("replacement", info);
    const auto produce = graph.addPass("initialize two images");
    graph.use(produce, first, RenderGraphUsage::TransferDst, true);
    graph.use(produce, kept, RenderGraphUsage::TransferDst, true);
    const auto consume = graph.addPass("read two images");
    graph.use(consume, first, RenderGraphUsage::Sampled, false);
    graph.use(consume, kept, RenderGraphUsage::Sampled, false);
    const auto replace = graph.addPass("reuse first slot");
    graph.dependsOn(replace, consume);
    graph.use(replace, next, RenderGraphUsage::TransferDst, true);
    graph.use(replace, kept, RenderGraphUsage::Sampled, false);
    std::string error;
    check(graph.compile(error), "Compile batched alias test");
    graph.realizeResources(pool, 3);
    check(graph.image(first) == graph.image(next) && graph.image(first) != graph.image(kept),
          "Distinct live images and reused retired image");
    backend.executeOneShot([&](rhi::ICommandRecorder& recorder) {
        graph.execute(&recorder);
        // Repeated transitions of one subresource require ordered scalar barriers.
        rhi::ImageBarrierDesc steps[2]{};
        steps[0].image = graph.image(next);
        steps[0].oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        steps[0].newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        steps[0].srcStageMask = VK_PIPELINE_STAGE_TRANSFER_BIT;
        steps[0].dstStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
        steps[0].srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        steps[0].dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
        steps[1] = steps[0];
        std::swap(steps[1].oldLayout, steps[1].newLayout);
        std::swap(steps[1].srcStageMask, steps[1].dstStageMask);
        std::swap(steps[1].srcAccessMask, steps[1].dstAccessMask);
        recorder.imageBarriers(steps, 2);
    });
    pool.retireFrame(3);
    pool.trim();
    check(pool.liveCount() == 0, "Release aliased and independent allocations");
}

static void verifyDynamicDraw(rhi::VulkanRhi& backend, bool enabled, const std::string& shaders) {
    rhi::VulkanCommandRecorder legacy(VK_NULL_HANDLE);
    check(!legacy.supportsDynamicRendering(), "Legacy recorder must select render passes");
    bool rejected = false;
    try { legacy.beginDynamicRendering(VkRenderingInfo{VK_STRUCTURE_TYPE_RENDERING_INFO}); }
    catch (const std::logic_error&) { rejected = true; }
    check(rejected, "Legacy recorder must reject a dynamic scope");
    if (!enabled) return;
    auto& allocator = backend.allocator();
    TransientResourcePool pool(allocator);
    const VkExtent2D extent{8, 8};
    const auto color = pool.acquireImage({"dynamic-clear", 8, 8, VK_FORMAT_R8G8B8A8_UNORM,
        VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT}, 1);
    const auto pixels = pool.acquireBuffer(8 * 8 * 4, VK_BUFFER_USAGE_TRANSFER_DST_BIT, true, 1);
    auto view = backend.createImageView(color.image.image, VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_ASPECT_COLOR_BIT, 1);
    struct DrawResources {
        rhi::VulkanRhi& backend;
        VkDescriptorSetLayout set{};
        VkPipelineLayout layout{};
        VkShaderModule vertex{}, fragment{};
        VkPipeline pipeline{};
        ~DrawResources() {
            backend.destroyPipeline(pipeline);
            backend.destroyShaderModule(fragment);
            backend.destroyShaderModule(vertex);
            backend.destroyPipelineLayout(layout);
            backend.destroyDescriptorSetLayout(set);
        }
    } draw{backend};
    try {
        draw.set = backend.createDescriptorSetLayout({});
        draw.layout = backend.createPipelineLayout(draw.set, nullptr);
        draw.vertex = backend.createShaderModule(readBinaryFile(shaders + "/probes/specialization_test.vert.spv"));
        draw.fragment = backend.createShaderModule(readBinaryFile(shaders + "/probes/specialization_test.frag.spv"));
        rhi::GraphicsPipelineDesc pipeline;
        pipeline.layout = draw.layout;
        pipeline.vertexShader = draw.vertex;
        pipeline.fragmentShader = draw.fragment;
        // Use endpoints exactly representable in UNORM8 on both Vulkan entry paths.
        pipeline.fragmentSpecialization = {{15, 0x3f800000u}};
        pipeline.vertexSpecialization = {{0, 0x3f800000u}};
        pipeline.cullMode = VK_CULL_MODE_NONE;
        pipeline.depthTest = pipeline.depthWrite = false;
        pipeline.colorAttachmentCount = 1;
        pipeline.dynamicAttachments.emplace();
        pipeline.dynamicAttachments->colorFormats = {VK_FORMAT_R8G8B8A8_UNORM};
        draw.pipeline = backend.createGraphicsPipeline(pipeline);
        backend.executeOneShot([&](rhi::ICommandRecorder& rec) {
            check(rec.supportsDynamicRendering(), "Native recorder must expose the enabled feature");
            rhi::ImageBarrierDesc barrier{};
            barrier.image = color.image.image;
            barrier.newLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
            barrier.srcStageMask = VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT;
            barrier.dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
            barrier.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
            rec.imageBarrier(barrier);
            VkRenderingAttachmentInfo attachment{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
            attachment.imageView = view;
            attachment.imageLayout = barrier.newLayout;
            attachment.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
            attachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
            attachment.clearValue.color = {{1.F, 0.F, 0.F, 1.F}};
            VkRenderingInfo rendering{VK_STRUCTURE_TYPE_RENDERING_INFO};
            rendering.renderArea.extent = extent;
            rendering.layerCount = 1;
            rendering.colorAttachmentCount = 1;
            rendering.pColorAttachments = &attachment;
            rec.beginDynamicRendering(rendering);
            rec.setViewport(8, 8);
            rec.setScissor({4, 4}, {2, 2});
            rec.bindPipeline(draw.pipeline);
            rec.draw(3);
            rec.endDynamicRendering();
            barrier.oldLayout = attachment.imageLayout;
            barrier.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
            barrier.srcStageMask = barrier.dstStageMask;
            barrier.srcAccessMask = barrier.dstAccessMask;
            barrier.dstStageMask = VK_PIPELINE_STAGE_TRANSFER_BIT;
            barrier.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
            rec.imageBarrier(barrier);
            rec.copyImageToBuffer(barrier.image, pixels.buffer.buffer, extent);
        });
        allocator.invalidate(pixels.buffer, 0, 256);
        const auto* data = static_cast<const unsigned char*>(pixels.buffer.mapped);
        const auto* center = data + (8 * 4 + 4) * 4;
        std::cout << "dynamic center RGBA=" << +center[0] << ',' << +center[1] << ','
                  << +center[2] << ',' << +center[3] << '\n';
        for (unsigned y = 0; y < 8; ++y) for (unsigned x = 0; x < 8; ++x) {
            const auto* pixel = data + (8 * y + x) * 4;
            const bool inside = x >= 2 && x < 6 && y >= 2 && y < 6;
            if (inside) check(pixel[0] == 0 && pixel[1] == 255 && pixel[2] == 255 && pixel[3] == 255,
                              "Dynamic pipeline did not draw the expected fragment");
            else check(pixel[0] == 255 && pixel[1] == 0 && pixel[2] == 0 && pixel[3] == 255,
                       "Dynamic clear outside scissor changed");
        }
    } catch (...) {
        backend.destroyImageView(view);
        throw;
    }
    backend.destroyImageView(view);
    std::cout << "dynamic-rendering=16 drawn pixels and 48 clear pixels verified\n";
}

int main(int argc, char** argv) {
    try {
        const bool useExtension = argc == 3 && std::string(argv[2]) == "--khr";
        check(argc == 2 || useExtension, "Expected shader directory and optional --khr");
        VulkanDevice native;
        native.open(useExtension);
        if (useExtension && !native.dynamicRendering) return 77;
        rhi::GpuAllocator allocator;
        allocator.initialize(native.instance, native.physical, native.device, VK_API_VERSION_1_1);
        rhi::VulkanRhiOptions options;
        options.dynamicRenderingEnabled = native.dynamicRendering;
        rhi::VulkanRhi backend(native.device, native.physical, native.queue, native.commands, allocator, options);
        VkImageCreateInfo volume{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
        volume.imageType = VK_IMAGE_TYPE_3D;
        volume.extent = {8, 8, 4};
        volume.mipLevels = 1;
        volume.arrayLayers = 1;
        volume.samples = VK_SAMPLE_COUNT_1_BIT;
        volume.format = VK_FORMAT_R8G8B8A8_UNORM;
        volume.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
        if (backend.supportsImage(volume)) verify(backend, volume, VK_IMAGE_VIEW_TYPE_3D);
        else std::cout << "3D format unsupported\n";
        auto array = volume;
        array.imageType = VK_IMAGE_TYPE_2D;
        array.extent.depth = 1;
        array.arrayLayers = 3;
        if (backend.supportsImage(array)) verify(backend, array, VK_IMAGE_VIEW_TYPE_2D_ARRAY);
        else std::cout << "2D array format unsupported\n";
        array.arrayLayers = UINT32_MAX;
        check(!backend.supportsImage(array), "Reject layers beyond the device limit");
        array.arrayLayers = 1;
        check(backend.supportsImage(array), "Use single-layer fallback");
        verify(backend, array, VK_IMAGE_VIEW_TYPE_2D);
        verifyImageAliases(backend, array);
        auto cloud = allocator.createImage3D({8, 8, 4}, volume.format, volume.usage, 2);
        auto waves = allocator.createImage2DArray({8, 8}, 4, volume.format, volume.usage, 2);
        const bool shapesMatch = cloud.depth == 4 && cloud.arrayLayers == 1 && cloud.mipLevels == 2
            && waves.depth == 1 && waves.arrayLayers == 4 && waves.mipLevels == 2;
        allocator.destroyImage(waves);
        allocator.destroyImage(cloud);
        check(shapesMatch, "Typed volume and array allocations must preserve their shapes");
        verifyDynamicDraw(backend, native.dynamicRendering, argv[1]);
    } catch (const std::exception& failure) {
        std::cerr << failure.what() << '\n';
        return 1;
    }
}
