#include "render/features/atmosphere/AtmosphereFeature.hpp"
#include "render/features/ocean/FftOceanFeature.hpp"
#include "render/features/volumetric_clouds/VolumetricCloudsFeature.hpp"
#include "rhi/NullRhi.hpp"
#include "scene/RenderComponentSet.hpp"

#include <algorithm>
#include <iostream>
#include <set>

namespace {
using namespace azurerender;
using namespace azurerender::rhi;

void require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

template<class Exception, class F>
void expect(F&& fn) {
    try {
        fn();
    } catch (const Exception&) {
        return;
    }
    throw std::runtime_error("Expected transaction failure");
}

struct InjectedFailure {};

// Forward to the recording mock, stopping at the requested lifetime boundary.
struct FaultBackend final : IRhi {
    NullRhi impl;
    bool rejectWrites = false;
    bool rejectSets = false;
    bool recycleSampler = false;
    unsigned bufferWrites = 0;
    bool rejectFoamSampler = false;
    std::vector<SamplerDesc> foamSamplers;
    std::shared_ptr<void> retained;
    int beforeViewFailure = -1;
    unsigned views = 0;
    enum class Fault { None, Reject, Pending };
    Fault fault = Fault::None;

    void executeOneShot(const std::function<void(ICommandRecorder&)>&) override {
        throw std::logic_error("Feature textures require an owned submission");
    }
    void executeOwnedOneShot(std::shared_ptr<void> owner,
                             const std::function<void(ICommandRecorder&)>& record) override {
        require(owner && !retained, "Invalid pending ownership");
        impl.executeOneShot(record);
        if (fault == Fault::Pending) retained = std::move(owner);
        if (fault != Fault::None) throw InjectedFailure{};
    }
    VkImageView createImageView(VkImage image, VkFormat format, VkImageAspectFlags aspect,
                                uint32_t levels, uint32_t base, VkImageViewType type, uint32_t layers) override {
        if (beforeViewFailure == 0) throw InjectedFailure{};
        if (beforeViewFailure > 0) --beforeViewFailure;
        const auto result = impl.createImageView(image, format, aspect, levels, base, type, layers);
        ++views;
        return result;
    }
    void destroyImageView(VkImageView view) override {
        --views;
        impl.destroyImageView(view);
    }
    IGpuAllocator& allocator() override { return impl.allocator(); }
    bool supportsSampledImage(VkFormat format, bool linearFilter) const override {
        return impl.supportsSampledImage(format, linearFilter);
    }
    void copyBuffer(const GpuBuffer& source, const GpuBuffer& destination, VkDeviceSize size) override {
        return impl.copyBuffer(source, destination, size);
    }
    void transitionImageLayout(const GpuImage& image,
        VkImageLayout oldLayout, VkImageLayout newLayout, std::uint32_t mipLevels) override {
        return impl.transitionImageLayout(image, oldLayout, newLayout, mipLevels);
    }
    void copyBufferToImage(const GpuBuffer& source,
        const GpuImage& destination, std::uint32_t width, std::uint32_t height, std::uint32_t mipLevels = 1, std::uint32_t bytesPerTexel = 4) override {
        return impl.copyBufferToImage(source, destination, width, height, mipLevels, bytesPerTexel);
    }
    void clearImage(const GpuImage& image) override { return impl.clearImage(image); }
    void generateMipmaps(const GpuImage& image,
        VkFormat format, std::uint32_t width, std::uint32_t height, std::uint32_t mipLevels) override {
        return impl.generateMipmaps(image, format, width, height, mipLevels);
    }
    VkSampler createSampler(const SamplerDesc& desc) override {
        if (desc.maxLod == 10.F) {
            if (rejectFoamSampler) throw InjectedFailure{};
            foamSamplers.push_back(desc);
        }
        if (recycleSampler) return reinterpret_cast<VkSampler>(55);
        return impl.createSampler(desc);
    }
    void destroySampler(VkSampler sampler) override { return impl.destroySampler(sampler); }
    VkShaderModule createShaderModule(const std::vector<char>& code) override {
        return impl.createShaderModule(code);
    }
    void destroyShaderModule(VkShaderModule shader) override { return impl.destroyShaderModule(shader); }
    VkPipelineLayout createPipelineLayout(VkDescriptorSetLayout setLayout,
        const PushConstantRangeDesc* pushConstants) override {
        return impl.createPipelineLayout(setLayout, pushConstants);
    }
    void destroyPipelineLayout(VkPipelineLayout layout) override {
        return impl.destroyPipelineLayout(layout);
    }
    VkPipeline createComputePipeline(const ComputePipelineDesc& desc) override {
        return impl.createComputePipeline(desc);
    }
    VkPipeline createGraphicsPipeline(const GraphicsPipelineDesc& desc) override {
        return impl.createGraphicsPipeline(desc);
    }
    void destroyPipeline(VkPipeline pipeline) override { return impl.destroyPipeline(pipeline); }
    VkDescriptorSetLayout createDescriptorSetLayout(const std::vector<DescriptorBindingDesc>& bindings) override {
        return impl.createDescriptorSetLayout(bindings);
    }
    void destroyDescriptorSetLayout(VkDescriptorSetLayout layout) override {
        return impl.destroyDescriptorSetLayout(layout);
    }
    VkDescriptorPool createDescriptorPool(const DescriptorPoolDesc& desc) override {
        return impl.createDescriptorPool(desc);
    }
    void destroyDescriptorPool(VkDescriptorPool pool) override {
        return impl.destroyDescriptorPool(pool);
    }
    std::vector<VkDescriptorSet> allocateDescriptorSets(VkDescriptorPool pool,
        VkDescriptorSetLayout layout, std::uint32_t count) override {
        if (rejectSets) throw InjectedFailure{};
        return impl.allocateDescriptorSets(pool, layout, count);
    }
    void writeDescriptorImage(const DescriptorImageWrite& write) override {
        impl.writeDescriptorImage(write);
        if (rejectWrites) throw InjectedFailure{};
    }
    void writeDescriptorImageArray(const DescriptorImageArrayWrite& write) override {
        return impl.writeDescriptorImageArray(write);
    }
    void writeDescriptorBuffer(const DescriptorBufferWrite& write) override {
        impl.writeDescriptorBuffer(write);
        ++bufferWrites;
        if (rejectWrites) throw InjectedFailure{};
    }
    VkRenderPass createRenderPass(const RenderPassDesc& desc) override {
        return impl.createRenderPass(desc);
    }
    void destroyRenderPass(VkRenderPass renderPass) override {
        return impl.destroyRenderPass(renderPass);
    }
    VkFramebuffer createFramebuffer(const FramebufferDesc& desc) override {
        return impl.createFramebuffer(desc);
    }
    void destroyFramebuffer(VkFramebuffer framebuffer) override {
        return impl.destroyFramebuffer(framebuffer);
    }
};

void scopes() {
    using namespace textureUse;
    using Usage = RenderGraphUsage;
    NullRhi api;
    std::unique_ptr<FeatureTexture> image;
    FeatureTextureBatch batch(api);
    expect<std::invalid_argument>([&] {
        batch.add(image, VK_IMAGE_VIEW_TYPE_2D, {1, 1, 1}, VK_FORMAT_R32_SFLOAT, 1, 1, {{}, computeRead});
    });
    const auto check = [&](FeatureTextureUsage usage, Usage op, bool write, FeatureTextureScope next,
                           bool split = false) {
        api.calls.clear();
        batch.add(image, VK_IMAGE_VIEW_TYPE_2D_ARRAY, {33, 17, 1}, VK_FORMAT_R32_SFLOAT, 4, 5, usage);
        batch.commit();
        ImageBarrierDesc expected{};
        expected.image = image->image();
        expected.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        expected.newLayout = VK_IMAGE_LAYOUT_GENERAL;
        expected.layerCount = 4;
        expected.mipLevels = 5;
        expected.srcStageMask = VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT;
        expected.srcAccessMask = 0;
        expected.dstStageMask = usage.first.stages;
        expected.dstAccessMask = usage.first.access;
        NullCommandRecorder recorder;
        recorder.imageBarrier(expected);
        unsigned matches = 0;
        for (const auto& call : api.calls) {
            if (call.name == "imageBarrier" && call.detail == recorder.calls.front().detail) ++matches;
        }
        require(matches == 1, "Unexpected first transition");

        for (unsigned attempt = 0; attempt < 3; ++attempt) {
            RenderGraph graph;
            const auto id = image->import(graph, "scope").resource;
            const auto& entry = graph.resources().at(id);
            const auto& state = entry.initial;
            const auto stages = usage.first.stages | usage.subsequent.stages;
            const auto access = usage.first.access | usage.subsequent.access;
            require(entry.restoreImportLayout && state.newLayout == VK_IMAGE_LAYOUT_GENERAL &&
                    state.oldLayout == state.newLayout && state.srcStageMask == stages &&
                    state.dstStageMask == stages && state.srcAccessMask == access &&
                    state.dstAccessMask == access, "Incorrect imported state");
            if (!attempt) continue; // Abandon before compilation.
            const auto pass = graph.addCommandPass("consumer", [](auto&) {});
            if (split) graph.setQueue(pass, RenderGraphQueue::AsyncCompute);
            graph.use(pass, id, op, write);
            graph.markSideEffect(pass);
            std::string error;
            require(graph.compile(error, 0, split ? 1 : 0), "Texture graph compilation failed");
            const auto& barrier = graph.barriers().at(0).image;
            require(barrier.layerCount == 4 && barrier.mipLevels == 5 &&
                    barrier.baseMipLevel == 0 && barrier.image == image->image(), "Incorrect barrier range");
            require(barrier.dstStageMask == next.stages && barrier.dstAccessMask == next.access,
                    "Unexpected consumer scope");
            if (split) {
                require(barrier.srcStageMask == VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT && !barrier.srcAccessMask &&
                        barrier.ownership.source == 0 && barrier.ownership.destination == 1, "Invalid acquire");
            } else {
                require(barrier.srcStageMask == stages && barrier.srcAccessMask == access, "Invalid prior scope");
            }
        }
    };
    check({}, Usage::Storage, true, computeWrite);
    check({}, Usage::Storage, false, computeRead);
    check({computeWrite, vertexRead | copySource}, Usage::VertexSampled, false, vertexRead);
    check({computeWrite, vertexRead | fragmentRead}, Usage::GraphicsStorage, false, vertexRead | fragmentRead);
    check({fragmentRead, fragmentRead}, Usage::Sampled, false, fragmentRead);
    check({computeRead | computeWrite, fragmentRead}, Usage::ComputeSampled, false, computeRead, true);
    check({computeRead | computeWrite, fragmentRead | copySource}, Usage::Storage, true, computeWrite, true);
    check({copyDestination, copySource}, Usage::TransferDst, true, copyDestination);
    check({computeWrite, copySource}, Usage::TransferSrc, false, copySource);
    check({colorWrite, colorLoad | copySource}, Usage::ColorAttachment, true, colorWrite);
}

void checkTextureUses(const RenderGraph& graph) {
    for (const auto& pass : graph.passes()) {
        for (const auto& use : pass.uses) {
            const auto& resource = graph.resources().at(use.resource);
            if (!resource.initial.image || !resource.restoreImportLayout) continue;
            const auto& state = resource.initial;
            const auto covers = [&](FeatureTextureScope scope) {
                require((state.dstStageMask & scope.stages) == scope.stages &&
                        (state.dstAccessMask & scope.access) == scope.access, "Missing texture dependency");
            };
            using namespace textureUse;
            switch (use.usage) {
            case RenderGraphUsage::Storage: covers(use.write ? computeWrite : computeRead); break;
            case RenderGraphUsage::Sampled: covers(fragmentRead); break;
            case RenderGraphUsage::ComputeSampled: covers(computeRead); break;
            case RenderGraphUsage::GraphicsStorage: covers(vertexRead | fragmentRead); break;
            case RenderGraphUsage::VertexSampled: covers(vertexRead); break;
            default: throw std::runtime_error("Undeclared feature texture use");
            }
        }
    }
}



void atmosphereScopes(AtmosphereFeature& sky, const RenderContext& context) {
    AtmosphereComponent medium;
    medium.enabled = true;
    auto components = std::make_shared<scene::RenderComponentSet>();
    components->values.emplace(medium.kTypeId, medium);
    auto snapshot = std::make_shared<scene::SceneDescription>();
    snapshot->nodes.emplace_back().renderComponents = components;
    SceneFrameData frame;
    frame.sceneSnapshot = snapshot;
    using namespace textureUse;
    constexpr std::array<FeatureTextureScope, 4> expected{{
        computeWrite | computeRead | fragmentRead | copySource,
        computeWrite | computeRead,
        computeWrite | computeRead | fragmentRead,
        computeWrite | fragmentRead
    }};
    for (unsigned i = 0; i < 3; ++i) {
        sky.prepare(frame);
        RenderGraph graph;
        RenderGraphBlackboard board;
        sky.declarePasses(graph, {}, context, board);
        require(graph.resources().size() == expected.size(), "Missing atmosphere tables");
        require(graph.passes().size() == (i == 2 ? 2u : 4u), "Unexpected atmosphere reuse");
        for (unsigned j = 0; j < expected.size(); ++j) {
            const auto& state = graph.resources()[j].initial;
            require(state.dstStageMask == expected[j].stages && state.dstAccessMask == expected[j].access,
                    "Atmosphere dependency mismatch");
        }
        checkTextureUses(graph);
        if (i == 1) sky.onFrameSubmitted(i);
        else sky.onFrameAbandoned();
    }
}


void foamLifecycle(const std::string& shaders) {
    FaultBackend api;
    api.impl.collectImageUploads = true;
    RenderContext context;
    context.rhi = &api;
    context.allocator = &api.allocator();
    context.shaderDirectory = shaders;
    context.maxFramesInFlight = 2;
    context.renderExtent = {65, 49};
    context.sceneColorFormat = VK_FORMAT_R16G16B16A16_SFLOAT;
    context.depthFormat = VK_FORMAT_D32_SFLOAT;
    const auto sceneWithWater = [](bool enabled) {
        auto data = std::make_shared<scene::RenderComponentSet>();
        OceanSurfaceComponent surface;
        surface.enabled = enabled;
        data->values.emplace(surface.kTypeId, surface);
        auto scene = std::make_shared<scene::SceneDescription>();
        scene->nodes.emplace_back().renderComponents = data;
        return scene;
    };
    SceneFrameData enabled, disabled;
    enabled.sceneSnapshot = sceneWithWater(true);
    disabled.sceneSnapshot = sceneWithWater(false);
    auto& uploads = api.impl.imageUploads;
    const auto released = [&] {
        const auto stats = api.allocator().statistics();
        require(!api.views && !stats.liveImages && !stats.liveBuffers, "Foam resource leak");
    };
    FftOceanFeature a(16), b(16);
    a.attach(context);
    a.detach(context);
    require(uploads.empty(), "Missing component triggered attach upload");
    context.scene = *enabled.sceneSnapshot;
    context.sceneColorFormat = VK_FORMAT_UNDEFINED;
    a.attach(context);
    a.prepare(enabled);
    require(uploads.empty(), "Compute-only feature acquired foam");
    context.sceneColorFormat = VK_FORMAT_R16G16B16A16_SFLOAT;
    a.resize(context);
    require(uploads.size() == 1, "Renderable view skipped prebuild");
    a.detach(context);
    released();
    uploads.clear();
    api.foamSamplers.clear();

    context.scene = *disabled.sceneSnapshot;
    a.attach(context);
    a.prepare(disabled);
    require(uploads.empty(), "Disabled ocean acquired foam");
    const auto before = api.allocator().statistics();
    const auto views = api.views;
    api.rejectFoamSampler = true;
    expect<InjectedFailure>([&] { a.prepare(enabled); });
    a.onFrameAbandoned();
    const auto after = api.allocator().statistics();
    require(before.liveImages == after.liveImages && before.liveBuffers == after.liveBuffers &&
            views == api.views, "Failed foam upload leaked");
    api.rejectFoamSampler = false;
    a.prepare(enabled);
    require(uploads.size() == 2 && api.foamSamplers.size() == 1, "Deferred acquisition retry failed");
    a.onFrameAbandoned();
    for (unsigned i = 0; i < 5; ++i) {
        a.prepare(disabled);
        a.prepare(enabled);
        a.resize(context);
    }
    require(uploads.size() == 2, "Repeated toggle or resize uploaded foam");

    context.scene = *enabled.sceneSnapshot;
    b.attach(context);
    require(uploads.size() == 3, "Missing per-view upload at attach");
    a.detach(context);
    b.prepare(enabled);
    b.detach(context);
    released();
    api.rejectFoamSampler = true;
    expect<InjectedFailure>([&] { b.attach(context); });
    b.detach(context);
    released();
    api.rejectFoamSampler = false;
    b.attach(context);
    b.prepare(enabled);
    b.detach(context);
    released();
    require(uploads.size() == 5 && api.foamSamplers.size() == 3, "Reload upload count");
    for (const auto& upload : uploads) {
        require(upload.width == 1024 && upload.height == 1024 && upload.levels == 11 &&
                upload.pixels.size() == 5592404 && upload.pixels == uploads.front().pixels,
                "Foam mip data mismatch");
    }
    for (const auto& sampler : api.foamSamplers) {
        require(sampler.filter == VK_FILTER_LINEAR && sampler.effectiveMagFilter() == VK_FILTER_LINEAR &&
                sampler.mipmapLinear && sampler.maxAnisotropy == 4.F && sampler.maxLod == 10.F &&
                sampler.addressU == VK_SAMPLER_ADDRESS_MODE_REPEAT &&
                sampler.addressV == VK_SAMPLER_ADDRESS_MODE_REPEAT, "Foam sampler mismatch");
    }
}


void descriptorUpdates() {
    FaultBackend api;
    const std::vector<DescriptorBindingDesc> fields{
        {0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT},
        {1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT},
        {2, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT}
    };
    api.rejectSets = true;
    expect<InjectedFailure>([&] { FeatureBindings failed(api, fields, 2, {}); });
    api.rejectSets = false;
    FeatureBindings sets(api, fields, 2, {});
    auto& writes = api.impl.descriptorImageWrites;
    api.recycleSampler = true;
    auto sampler = std::make_unique<FeatureSampler>(api, VK_FILTER_LINEAR);
    FeatureImageBinding image{0, reinterpret_cast<VkImageView>(41), {16, 16, 1}, newFeatureLifetime()};
    sets.sampled(0, 0, image, *sampler);
    sets.sampled(0, 0, image, *sampler);
    sets.sampled(1, 0, image, *sampler);
    require(writes.size() == 2 && writes[0].set != writes[1].set, "Descriptor slot isolation");
    sets.sampled(0, 0, image, *sampler, VK_IMAGE_LAYOUT_GENERAL);
    image.lifetime = newFeatureLifetime();
    sets.sampled(0, 0, image, *sampler, VK_IMAGE_LAYOUT_GENERAL);
    require(writes.size() == 4, "Layout or view lifetime ignored");
    const auto previous = sampler->get();
    sampler.reset();
    sampler = std::make_unique<FeatureSampler>(api, VK_FILTER_LINEAR);
    require(previous == sampler->get(), "Sampler reuse fixture");
    sets.sampled(0, 0, image, *sampler, VK_IMAGE_LAYOUT_GENERAL);
    require(writes.size() == 5, "Recycled sampler ignored");

    sets.storage(1, 2, image);
    auto next = image;
    next.view = reinterpret_cast<VkImageView>(42);
    api.rejectWrites = true;
    expect<InjectedFailure>([&] { sets.storage(1, 2, next); });
    api.rejectWrites = false;
    sets.storage(1, 2, image);
    sets.storage(1, 2, image);
    require(writes.size() == 8 && writes.back().view == image.view, "Failed image write poisoned retry");
    sets.storage(1, 2, next);
    require(writes.size() == 9 && writes.back().view == next.view, "Changed mip view ignored");

    RenderGraph graph;
    ImageBarrierDesc initial{};
    initial.image = reinterpret_cast<VkImage>(43);
    const auto id = graph.importImage("screen", initial, image.view);
    const auto screen = [&] { sets.screen(0, 0, graph, id, *sampler, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL); };
    screen();
    screen();
    sets.invalidateTargets();
    screen();
    require(writes.size() == 11, "Screen generation mismatch");
    image.lifetime = 0;
    sets.sampled(0, 0, image, *sampler);
    sets.sampled(0, 0, image, *sampler);
    require(writes.size() == 13, "Untracked image incorrectly cached");

    GpuBuffer buffer{};
    buffer.buffer = reinterpret_cast<VkBuffer>(44);
    buffer.size = 64;
    auto lifetime = newFeatureLifetime();
    sets.buffer(0, 1, buffer, lifetime);
    sets.buffer(0, 1, buffer, lifetime);
    buffer.size = 128;
    sets.buffer(0, 1, buffer, lifetime);
    lifetime = newFeatureLifetime();
    sets.buffer(0, 1, buffer, lifetime);
    require(api.bufferWrites == 3, "Range or buffer lifetime ignored");
    api.rejectWrites = true;
    buffer.size = 64;
    expect<InjectedFailure>([&] { sets.buffer(0, 1, buffer, lifetime); });
    api.rejectWrites = false;
    buffer.size = 128;
    sets.buffer(0, 1, buffer, lifetime);
    require(api.bufferWrites == 5, "Failed buffer write poisoned retry");
    expect<std::out_of_range>([&] { sets.storage(2, 2, image); });
}



void transactions() {
    FaultBackend api;
    auto& allocator = static_cast<NullGpuAllocator&>(api.allocator());
    {
        std::unique_ptr<FeatureTexture> volume, array;
        auto replace = [&](unsigned side) {
            FeatureTextureBatch batch(api);
            batch.add(volume, VK_IMAGE_VIEW_TYPE_3D, {side, side, 4}, VK_FORMAT_R16G16B16A16_SFLOAT);
            batch.add(array, VK_IMAGE_VIEW_TYPE_2D_ARRAY, {side, side, 1}, VK_FORMAT_R32G32_SFLOAT, 4, 4);
            batch.commit();
            batch.commit();
        };
        {
            FeatureTextureBatch cancelled(api);
            expect<std::invalid_argument>([&] {
                cancelled.add(volume, VK_IMAGE_VIEW_TYPE_2D, {0, 5, 1}, VK_FORMAT_R32_SFLOAT);
            });
            cancelled.add(volume, VK_IMAGE_VIEW_TYPE_2D, {8, 8, 1}, VK_FORMAT_R32_SFLOAT);
            expect<std::invalid_argument>([&] {
                cancelled.add(volume, VK_IMAGE_VIEW_TYPE_2D, {9, 9, 1}, VK_FORMAT_R32_SFLOAT);
            });
        }
        require(api.impl.calls.empty() && !volume, "Cancelled batch published resources");
        replace(32);
        const auto prior = volume->view();
        const auto priorArray = array->image();
        const auto unchanged = [&] {
            require(volume->view() == prior && array->image() == priorArray, "Published partial group");
            require(api.views == 6 && allocator.statistics().liveImages == 2, "Staged resource leak");
        };
        unchanged();
        RenderGraph graph;
        const auto binding = array->import(graph, "test.array");
        const auto initial = graph.resources().at(binding.resource).initial;
        require(initial.mipLevels == 4 && initial.layerCount == 4, "Incomplete mip or array transition");
        std::set<VkImageView> views;
        for (unsigned i = 0; i < 4; ++i) views.insert(array->mipView(i));
        require(views.size() == 4 && !views.count(array->view()), "Mip view aliases");
        for (int i : {0, 1}) {
            allocator.allocationFailureAfter = i;
            expect<std::bad_alloc>([&] { replace(17); });
            allocator.allocationFailureAfter = -1;
            unchanged();
        }
        for (int i = 0; i < 6; ++i) {
            api.beforeViewFailure = i;
            expect<InjectedFailure>([&] { replace(17); });
            unchanged();
        }
        api.beforeViewFailure = -1;
        api.fault = FaultBackend::Fault::Reject;
        expect<InjectedFailure>([&] { replace(17); });
        unchanged();
        api.fault = FaultBackend::Fault::Pending;
        expect<InjectedFailure>([&] { replace(17); });
        require(api.retained && api.views == 12 && allocator.statistics().liveImages == 4,
                "Released a batch before retirement");
        require(volume->view() == prior && array->image() == priorArray, "Published pending group");
        api.retained.reset();
        unchanged();
        api.fault = FaultBackend::Fault::None;
        replace(17);
        require(volume->view() != prior && array->image() != priorArray && array->matches({17, 17, 1}),
                "Replacement failed");
    }
    require(api.views == 0 && !allocator.statistics().liveImages, "Texture shutdown leak");
}

void lifecycle(const std::string& shaders, unsigned slots) {
    NullRhi api;
    RenderContext context;
    context.rhi = &api;
    context.allocator = &api.allocator();
    context.shaderDirectory = shaders;
    context.sceneColorFormat = VK_FORMAT_R16G16B16A16_SFLOAT;
    context.depthFormat = VK_FORMAT_D32_SFLOAT;
    context.maxFramesInFlight = slots;
    AtmosphereFeature sky;
    FftOceanFeature ocean(32);
    VolumetricCloudsFeature clouds;
    const auto check = [&](std::vector<std::string> expected) {
        std::vector<std::string> actual;
        for (const auto& call : api.calls) {
            if (call.name == "executeOneShot") actual.push_back(call.detail);
        }
        require(actual == expected, "Unexpected batch count or barrier count");
        api.calls.clear();
    };
    sky.attach(context);
    atmosphereScopes(sky, context);
    clouds.attach(context);
    ocean.attach(context);
    check({"4", "4", "6"});
    unsigned serial = 0;
    const auto frame = [&](bool submit, bool history) {
        context.currentFrame = serial % slots;
        SceneFrameData data;
        data.timeSeconds = double(serial) / 60.;
        clouds.prepare(data);
        ocean.prepare(data);
        RenderGraph graph;
        RenderGraphBlackboard board;
        SceneGraphResources resources{};
        ImageBarrierDesc barrier{};
        barrier.image = reinterpret_cast<VkImage>(1234);
        barrier.oldLayout = barrier.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        resources.color = graph.importImage("color", barrier, reinterpret_cast<VkImageView>(1235));
        barrier.image = reinterpret_cast<VkImage>(1236);
        barrier.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
        barrier.oldLayout = barrier.newLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL;
        resources.depth = graph.importImage("depth", barrier, reinterpret_cast<VkImageView>(1237));
        clouds.declarePasses(graph, resources, context, board);
        ocean.declarePasses(graph, resources, context, board);
        clouds.declareStagePasses(RenderFeatureStage::OpaqueScene, graph, resources, context, board);
        ocean.declareStagePasses(RenderFeatureStage::WaterSurface, graph, resources, context, board);
        checkTextureUses(graph);
        require((board.find(cloudHistoryProjection) != nullptr) == history, "Invalid cloud history");
        if (submit) {
            clouds.onFrameSubmitted(++serial);
            ocean.onFrameSubmitted(serial);
        } else {
            clouds.onFrameAbandoned();
            ocean.onFrameAbandoned();
        }
    };
    const auto resize = [&](unsigned width, unsigned height) {
        context.renderExtent = {width, height};
        clouds.resize(context);
        ocean.resize(context);
    };
    resize(0, 17);
    frame(false, false);
    check({});
    resize(65, 49);
    frame(true, false);
    check({std::to_string(2 + 2 * (slots + 1)), "2"});
    frame(true, true);
    check({"1"});
    for (unsigned i = 0; i < slots; ++i) frame(true, true);
    check({});
    resize(65, 49);
    frame(true, false);
    frame(true, true);
    check({});
    const auto active = api.allocator().statistics().liveImages;
    resize(0, 0);
    frame(false, false);
    check({});
    resize(67, 51);
    auto& allocator = static_cast<NullGpuAllocator&>(api.allocator());
    allocator.allocationFailureAfter = 3;
    expect<std::bad_alloc>([&] { frame(false, false); });
    clouds.onFrameAbandoned();
    ocean.onFrameAbandoned();
    allocator.allocationFailureAfter = -1;
    require(allocator.statistics().liveImages == active, "Resize lost original resources");
    check({});
    frame(false, false);
    check({std::to_string(2 + 2 * (slots + 1)), "1"});
    frame(true, false);
    check({});
    frame(true, true);
    check({"1"});
    clouds.detach(context);
    ocean.detach(context);
    sky.detach(context);
    require(!allocator.statistics().liveImages && !allocator.statistics().liveBuffers, "Detach leak");
}
} // namespace

int main(int argc, char** argv) try {
    require(argc == 2, "Shader directory required");
    scopes();
    foamLifecycle(argv[1]);
    descriptorUpdates();
    transactions();
    for (unsigned slots : {1u, 2u, 4u}) lifecycle(argv[1], slots);
    std::cout << "PASS owned groups, partial creation, rejection, delayed completion, retries, "
                 "zero and odd resize, history and detach across 1/2/4 slots\n";
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
