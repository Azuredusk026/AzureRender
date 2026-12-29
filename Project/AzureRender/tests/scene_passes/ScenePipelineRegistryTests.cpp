#include "render/scene_passes/ScenePipelineResources.hpp"
#include "render/scene_passes/ScenePipelineRegistry.hpp"
#include "render/scene_passes/SceneMaterialSampling.hpp"
#include "render/scene_passes/SceneSurfaceDemand.hpp"
#include "render/RenderContext.hpp"
#include "rhi/NullRhi.hpp"

#include <algorithm>
#include <iostream>
#include <set>
#include <stdexcept>
#include <type_traits>
#include <utility>

using namespace azurerender;
namespace {
using Registry = ScenePipelineRegistry;
static_assert(!std::is_copy_constructible_v<Registry> && !std::is_move_assignable_v<Registry>);

void require(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}

struct Failure {};
template<class Error = Failure, class F> void reject(F operation) {
    try { operation(); } catch (const Error&) { return; }
    throw std::runtime_error("Expected a failure");
}

struct Probe final : rhi::IRhi {
    rhi::NullRhi backend;
    std::set<VkShaderModule> modules;
    std::set<VkPipeline> pipelines;
    std::vector<VkShaderModule> acquired, released;
    std::vector<Registry::Description> recorded;
    unsigned shaderCall{}, failShader{}, pipelineCall{}, failPipeline{};
    bool failLayout{}, duplicate{};
    VkPipeline recycle{};
    unsigned layoutCount{};
    bool earlyLayout{};
    std::vector<VkPipeline> retired;
    SceneSetLayouts expected{};
    void prepareSets() {
        for (auto& set : expected) set = backend.createDescriptorSetLayout({});
        require(expected[0] != expected[1] && expected[1] != expected[2] && expected[0] != expected[2],
                "Scene table test must distinguish view, material and features");
    }
    void releaseSets() {
        require(!layoutCount, "Descriptor layout released before pipeline layout");
        for (auto set : expected) backend.destroyDescriptorSetLayout(set);
        expected = {};
    }

    VkShaderModule createShaderModule(const std::vector<char>& code) override {
        if (++shaderCall == failShader) throw Failure{};
        auto value = backend.createShaderModule(code);
        acquired.push_back(value);
        require(modules.insert(value).second, "Duplicate module");
        return value;
    }
    void destroyShaderModule(VkShaderModule shader) override {
        if (!modules.erase(shader)) duplicate = true;
        released.push_back(shader);
        backend.destroyShaderModule(shader);
    }
    void checkLayout(const rhi::PushConstantRangeDesc* range) {
        require(range && range->size == 80 &&
                range->stages == (VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT), "Layout contract");
        if (failLayout) throw Failure{};
        ++layoutCount;
    }
    VkPipelineLayout createPipelineLayout(VkDescriptorSetLayout layout, const rhi::PushConstantRangeDesc* range) override {
        require(!layout && !expected[0], "Unexpected single-set layout");
        checkLayout(range);
        return backend.createPipelineLayout(layout, range);
    }
    VkPipelineLayout createPipelineLayoutForSets(const VkDescriptorSetLayout* sets, std::uint32_t count,
                                                  const rhi::PushConstantRangeDesc* range) override {
        require(sets && count == expected.size() && std::equal(expected.begin(), expected.end(), sets),
                "Scene set layout order");
        checkLayout(range);
        return backend.createPipelineLayoutForSets(sets, count, range);
    }
    void destroyPipelineLayout(VkPipelineLayout value) override {
        earlyLayout |= !pipelines.empty();
        --layoutCount;
        backend.destroyPipelineLayout(value);
    }
    VkPipeline createGraphicsPipeline(const Registry::Description& desc) override {
        require(modules.count(desc.vertexShader) && (!desc.fragmentShader || modules.count(desc.fragmentShader)),
                "Released module used");
        if (++pipelineCall == failPipeline) throw Failure{};
        recorded.push_back(desc);
        const auto handle = recycle ? std::exchange(recycle, VK_NULL_HANDLE) : backend.createGraphicsPipeline(desc);
        require(pipelines.insert(handle).second, "Duplicate pipeline");
        return handle;
    }
    void destroyPipeline(VkPipeline value) override {
        retired.push_back(value);
        if (!pipelines.erase(value)) duplicate = true;
        backend.destroyPipeline(value);
    }
    VkDescriptorSetLayout createDescriptorSetLayout(const std::vector<rhi::DescriptorBindingDesc>& bindings) override {
        return backend.createDescriptorSetLayout(bindings);
    }
    void destroyDescriptorSetLayout(VkDescriptorSetLayout layout) override {
        backend.destroyDescriptorSetLayout(layout);
    }
    VkDescriptorPool createDescriptorPool(const rhi::DescriptorPoolDesc& desc) override {
        return backend.createDescriptorPool(desc);
    }
    void destroyDescriptorPool(VkDescriptorPool pool) override { backend.destroyDescriptorPool(pool); }
    std::vector<VkDescriptorSet> allocateDescriptorSets(VkDescriptorPool pool, VkDescriptorSetLayout layout,
                                                        unsigned count) override {
        return backend.allocateDescriptorSets(pool, layout, count);
    }
    rhi::IGpuAllocator& allocator() override { return backend.allocator(); }
    bool supportsSampledImage(VkFormat f,bool linear)const override {return backend.supportsSampledImage(f,linear);}
    void copyBuffer(const rhi::GpuBuffer& a,const rhi::GpuBuffer& b,VkDeviceSize s)override {backend.copyBuffer(a,b,s);}
    void transitionImageLayout(const rhi::GpuImage& a,VkImageLayout b,VkImageLayout c,unsigned d)override {backend.transitionImageLayout(a,b,c,d);}
    void copyBufferToImage(const rhi::GpuBuffer& a,const rhi::GpuImage& b,unsigned w,unsigned h,unsigned l,unsigned bytes)override {backend.copyBufferToImage(a,b,w,h,l,bytes);}
    void clearImage(const rhi::GpuImage& image)override {backend.clearImage(image);}
    void generateMipmaps(const rhi::GpuImage& i,VkFormat f,unsigned w,unsigned h,unsigned l)override {backend.generateMipmaps(i,f,w,h,l);}
    VkImageView createImageView(VkImage i,VkFormat f,VkImageAspectFlags a,unsigned l,unsigned b=0,VkImageViewType t=VK_IMAGE_VIEW_TYPE_2D,unsigned layers=1)override {return backend.createImageView(i,f,a,l,b,t,layers);}
    void destroyImageView(VkImageView value)override {backend.destroyImageView(value);}
    VkSampler createSampler(const rhi::SamplerDesc& desc)override {return backend.createSampler(desc);}
    void destroySampler(VkSampler value)override {backend.destroySampler(value);}
    void executeOneShot(const std::function<void(rhi::ICommandRecorder&)>& record)override {backend.executeOneShot(record);}
#define UNUSED_RHI_RESULT(type,name,args) type name args override {throw std::logic_error("Unexpected RHI operation: " #name);}
#define UNUSED_RHI_VOID(name,args) void name args override {throw std::logic_error("Unexpected RHI operation: " #name);}
    UNUSED_RHI_RESULT(VkPipeline,createComputePipeline,(const rhi::ComputePipelineDesc&))
    UNUSED_RHI_VOID(writeDescriptorBuffer,(const rhi::DescriptorBufferWrite&))
    UNUSED_RHI_VOID(writeDescriptorImage,(const rhi::DescriptorImageWrite&))
    UNUSED_RHI_VOID(writeDescriptorImageArray,(const rhi::DescriptorImageArrayWrite&))
    UNUSED_RHI_RESULT(VkRenderPass,createRenderPass,(const rhi::RenderPassDesc&))
    UNUSED_RHI_VOID(destroyRenderPass,(VkRenderPass))
    UNUSED_RHI_RESULT(VkFramebuffer,createFramebuffer,(const rhi::FramebufferDesc&))
    UNUSED_RHI_VOID(destroyFramebuffer,(VkFramebuffer))
#undef UNUSED_RHI_RESULT
#undef UNUSED_RHI_VOID
};

void mirroredRollback(const std::string& directory, bool indexed, bool shadow) {
    Probe gpu;
    SceneMaterialSampling sampling;
    RenderContext context;
    context.rhi = &gpu;
    context.shaderDirectory = directory;
    context.bindlessTextures = indexed;
    LoadedAsset source;
    auto& material = source.materials.emplace_back();
    material.materialFeatures = MaterialFeatureMirroredCoarseUv;
    material.materialProfileVersion = 2;
    SceneMaterialSampling::Setup setup{};
    setup.frameCount = 2;
    setup.bindless = indexed;
    const Registry::Programs programs{directory,indexed,false,false,false,false,false,false};
    const auto pass = reinterpret_cast<VkRenderPass>(std::uintptr_t{42});
    const Registry::Raster raster{pass,VK_SAMPLE_COUNT_1_BIT,2,false,true,true};
    const auto original = reinterpret_cast<VkPipeline>(std::uintptr_t{0xf004});
    Registry::Facing faces{};
    VkPipeline oldVariant{};
    gpu.recycle = original;
    gpu.failPipeline = 3; // first primary + mirrored UV succeeded, next primary fails
    reject([&]{
        Registry::Preparation epoch(sampling,context,setup,{&source});
        require(sampling.needsUv(), "Mirrored UV demand");
        Registry batch(gpu,sampling,programs,raster,nullptr);
        const auto desc = batch.material(VK_NULL_HANDLE);
        try {
            if (shadow) (void)batch.createShadows(desc,{pass,false,false});
            else batch.createFacing(faces,desc);
        } catch (const Failure&) {
            require(gpu.pipelines.count(original) == 0 && faces == Registry::Facing{}, "Primary not retired");
            oldVariant = sampling.materialUvPipeline(material,original);
            require(oldVariant != original && gpu.pipelines.count(oldVariant) == 1, "Derivative must belong to sampling");
            reject<std::logic_error>([&]{ Registry::Preparation retry(sampling,context,setup,{&source}); });
            throw;
        }
        epoch.complete();
    });
    require(!gpu.duplicate && gpu.modules.empty() && gpu.pipelines.empty() && !sampling.needsUv(),
            "Aborted build retained a variant");
    reject<std::logic_error>([&]{ (void)sampling.materialUvPipeline(material,original); });
    gpu.failPipeline = 0;
    gpu.recycle = original;
    {
        Registry::Preparation fresh(sampling,context,setup,{&source});
        Registry batch(gpu,sampling,programs,raster,nullptr);
        batch.createFacing(faces,batch.material(VK_NULL_HANDLE));
        const auto replacement = sampling.materialUvPipeline(material,original);
        require(faces.front() == original && replacement != oldVariant && gpu.pipelines.count(replacement) == 1,
                "Reused primary selected a stale derivative");
        fresh.complete();
    }
    sampling.reset();
    for (auto pipeline : faces) gpu.destroyPipeline(pipeline);
    require(gpu.pipelines.empty() && gpu.modules.empty() && !gpu.duplicate, "Rebuild cleanup");
}

void exercise(const std::string& directory, bool indexed) {
    Probe gpu;
    SceneMaterialSampling sampling;
    RenderContext context;
    context.rhi = &gpu;
    context.shaderDirectory = directory;
    context.bindlessTextures = indexed;
    LoadedAsset source;
    source.materials.resize(1);
    SceneMaterialSampling::Setup setup{};
    setup.frameCount = 2;
    setup.bindless = indexed;
    sampling.prepare(context, setup, {&source});
    Registry::Programs programs{directory, indexed, false, false, false, false, false, false};
    const auto pass = reinterpret_cast<VkRenderPass>(std::uintptr_t{42});
    Registry::Raster raster{pass, VK_SAMPLE_COUNT_1_BIT, 3, true, true, true};
    const auto path = directory + (indexed ? "/mesh_bindless.frag.spv" : "/mesh.frag.spv");
    const auto priorMaterial = sampling.createMaterialShaderModule(path);
    const auto priorUv = sampling.createUvShaderModule(directory + (indexed ? "/shadow_bindless.frag.spv" : "/shadow.frag.spv"));
    const auto previous = gpu.modules;
    require(previous.size() == 2, "Pre-existing sampling modules");
    for (unsigned point = 1; point <= 8; ++point) {
        gpu.acquired.clear();
        gpu.released.clear();
        gpu.shaderCall = 0;
        gpu.failShader = point;
        reject([&]{ Registry abandoned(gpu, sampling, programs, raster, nullptr); });
        require(gpu.acquired.size() == point - 1 && gpu.modules == previous && !gpu.duplicate, "Partial module rollback");
        std::reverse(gpu.acquired.begin(), gpu.acquired.end());
        require(gpu.released == gpu.acquired, "Module cleanup order");
    }
    gpu.failShader = 0;
    gpu.failLayout = true;
    gpu.prepareSets();
    reject([&]{
        Registry batch(gpu, sampling, programs, raster, nullptr);
        batch.createLayout(gpu.expected, 80);
    });
    require(gpu.modules == previous && !gpu.layoutCount, "Failed layout leaked modules");
    gpu.failLayout = false;
    for (unsigned slot : {0U, 1U, 0U}) {
        sampling.beginFrame(slot, false, {}, true, false, 0, 0);
        VkPipelineLayout layout{};
        Registry::Facing color{}, depth{};
        Registry::ShadowPipelines shadow{};
        VkPipeline background{}, resolve{};
        {
            Registry batch(gpu, sampling, programs, raster, nullptr);
            require(gpu.modules.size() == 10 && batch.materialFragmentPath() == path, "Missing scene programs");
            layout = batch.createLayout(gpu.expected, 80);
            auto main = batch.material(layout);
            auto copy = main;
            copy.renderPass = reinterpret_cast<VkRenderPass>(std::uintptr_t{52});
            copy.fragmentShader = priorMaterial;
            require(main.vertexAttributes.size() == 10 && main.vertexBindings.size() == 2 && main.layout == layout &&
                    main.depthWrite && main.depthTest && main.colorWriteMasks.at(2) == VK_COLOR_COMPONENT_R_BIT,
                    "Invalid main pipeline");
            const auto outline = batch.outline(main);
            require(outline.vertexAttributes.size() == 6 && outline.cullMode == VK_CULL_MODE_FRONT_BIT &&
                    !outline.depthWrite && !outline.alphaBlend, "Outline recipe");
            reject<std::logic_error>([&]{ batch.createOpaqueAndDepth(color, main, color, copy); });
            for (unsigned point = 1; point <= 8; ++point) {
                gpu.pipelineCall = 0;
                gpu.failPipeline = point;
                reject([&]{ batch.createOpaqueAndDepth(color, main, depth, copy); });
                require(gpu.pipelines.empty() && color == Registry::Facing{} && depth == Registry::Facing{},
                        "Partial facing output");
            }
            for (unsigned point : {1U,2U}) {
                gpu.pipelineCall = 0;
                gpu.failPipeline = point;
                reject([&]{ batch.createShadows(main, {pass,true,true}); });
                require(gpu.pipelines.empty(), "Shadow rollback failed");
            }
            gpu.pipelineCall = 0;
            gpu.failPipeline = 1;
            reject([&]{ batch.createResolve(layout); });
            require(gpu.modules.size() == 10 && gpu.pipelines.empty(), "Resolve rollback failed");
            gpu.failPipeline = 0;
            gpu.recorded.clear();
            batch.createOpaqueAndDepth(color, main, depth, copy);
            require(gpu.recorded.size() == 8, "Unexpected facing count");
            for (unsigned i = 0; i < 8; ++i) {
                const auto& desc = gpu.recorded[i];
                require(desc.renderPass == (i % 2 ? copy.renderPass : pass) &&
                        desc.frontFace == ((i/2) % 2 ? VK_FRONT_FACE_CLOCKWISE : VK_FRONT_FACE_COUNTER_CLOCKWISE) &&
                        desc.cullMode == static_cast<VkCullModeFlags>(i >= 4 ? VK_CULL_MODE_NONE : VK_CULL_MODE_BACK_BIT), "Facing order");
            }
            reject<std::logic_error>([&]{ batch.createFacing(color,main); });
            background = batch.createBackground(main);
            require(!gpu.recorded.back().depthTest && gpu.recorded.back().vertexAttributes.empty(), "Background");
            resolve = batch.createResolve(layout);
            require(gpu.recorded.back().depthCompare == VK_COMPARE_OP_ALWAYS && gpu.modules.size() == 10, "Resolve");
            shadow = batch.createShadows(main, {pass,true,true});
            const auto& object = gpu.recorded.back();
            require(!object.fragmentShader && object.depthBiasConstant == 8.F && !object.colorAttachmentCount &&
                    object.vertexSpecialization.size() == 1 && !shadow.coverage, "Object shadow");
        }
        require(gpu.modules == previous && gpu.pipelines.size() == 12 && gpu.layoutCount == 1, "Ownership transfer");
        for (auto pipeline : color) gpu.destroyPipeline(pipeline);
        for (auto pipeline : depth) gpu.destroyPipeline(pipeline);
        for (auto pipeline : {shadow.shaded, shadow.depth, background, resolve}) gpu.destroyPipeline(pipeline);
        gpu.destroyPipelineLayout(layout);
        gpu.releaseSets();
        gpu.prepareSets();
    }
    gpu.releaseSets();
    sampling.destroyUvShaderModule(priorUv);
    sampling.destroyMaterialShaderModule(priorMaterial);
    sampling.reset();
    require(gpu.modules.empty() && gpu.pipelines.empty() && !gpu.layoutCount && !gpu.duplicate, "Leaked or double release");
}
using Resources = ScenePipelineResources;
static_assert(std::is_same_v<decltype(std::declval<Resources&>().view()),const Resources::View&>);
static_assert(!std::is_copy_constructible_v<Resources> && !std::is_move_constructible_v<Resources>);

void surfaceRollback(const std::string& directory, bool indexed, bool objectShadows) {
    Probe gpu;
    SceneMaterialSampling sampling;
    RenderContext context{};
    context.rhi = &gpu;
    context.shaderDirectory = directory;
    context.bindlessTextures = indexed;
    LoadedAsset mesh;
    mesh.materials.emplace_back();
    SceneMaterialSampling::Setup setup{};
    setup.frameCount = 2;
    setup.bindless = indexed;
    sampling.prepare(context, setup, {&mesh});
    const auto pass = reinterpret_cast<VkRenderPass>(std::uintptr_t{42});
    const auto history = reinterpret_cast<VkRenderPass>(std::uintptr_t{43});
    Registry::Programs programs{directory, indexed, objectShadows, false, false, false, false, false};
    const Registry::Raster raster{pass, VK_SAMPLE_COUNT_1_BIT, 3, true, true, true};
    SceneSurfaceDemand demand;
    demand.stencils.push_back({{}, false, false});
    demand.vertexColorBlend = demand.additive = demand.vertexColorAdditive = true;
    demand.blendClass = static_cast<unsigned>(AssetMaterialClass::Generic);
    demand.earlyUnlit.emplace(true, true, true);
    demand.history.emplace(true, false);

    gpu.prepareSets();
    ScenePipelineResources resources;
    const auto build = [&](ScenePipelineResources::View& pending) {
        Registry batch(gpu, sampling, programs, raster, nullptr);
        pending.layout = batch.createLayout(gpu.expected, 80);
        auto desc = batch.material(pending.layout);
        desc.alphaBlend = true;
        desc.depthWrite = false;
        batch.createStencil(pending.surfaces, desc, demand, true);
        batch.createTransparency(pending.surfaces, desc, demand, history);
    };
    // Six groups of four facings. Interrupt both cached and directly created programs.
    constexpr unsigned calls = 24;
    for (unsigned point = 1; point <= calls; ++point) {
        gpu.pipelineCall = 0;
        gpu.failPipeline = point;
        reject([&] { resources.build(gpu, build); });
        require(!resources.ready() && gpu.pipelines.empty() && gpu.modules.empty() &&
                !gpu.layoutCount && !gpu.duplicate, "Partial surface pipeline rollback");
    }
    gpu.failPipeline = 0;
    gpu.recorded.clear();
    resources.build(gpu, build);
    require(gpu.pipelines.size() == calls && gpu.modules.empty(), "Failed to retry surface pipeline build");
    const auto& early = gpu.recorded.at(8);
    require(early.primaryColorBlend == rhi::PrimaryColorBlend::Additive && !early.colorWriteMasks.at(2) &&
            early.depthCompare == VK_COMPARE_OP_LESS_OR_EQUAL && early.vertexBindings[1].stride == 16,
            "Early unlit overlay must preserve the mask and vertex stream");
    const auto& layer = gpu.recorded.at(15);
    require(early.vertexShader == layer.vertexShader &&
            (early.vertexShader != gpu.recorded.at(4).vertexShader) == objectShadows,
            "Transparent layers need the plain mesh interface, independent of object shadows");
    require(layer.renderPass == history && layer.colorAttachmentCount == 1 && !layer.vertexBindings[1].stride &&
            layer.frontFace == VK_FRONT_FACE_CLOCKWISE && layer.cullMode == VK_CULL_MODE_NONE,
            "Projected history must retain mirrored, double-sided draws");
    resources.reset();
    demand.stencils.resize(SceneSurfaceDemand::maxStencilVariants + 1);
    reject<std::runtime_error>([&] { resources.build(gpu, build); });
    require(gpu.modules.empty() && gpu.pipelines.empty() && !gpu.layoutCount && !gpu.duplicate,
            "Stencil overflow must release the layout before retry");
    gpu.releaseSets();
}

void residentLifecycle() {
    Probe gpu;
    const rhi::PushConstantRangeDesc range{VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 80};
    // Two stencil groups. Surfaces, depth, outlines, shadows, background and resolve.
    constexpr unsigned total = 86 + 44 + 18 + 6 + 2;
    unsigned assigned = 0, stop = 0;
    auto populate = [&](Resources::View& view) {
        view.layout = gpu.createPipelineLayout({}, &range);
        view.resolveLayout = gpu.createPipelineLayout({}, &range);
        auto assign = [&](VkPipeline& handle) {
            handle = reinterpret_cast<VkPipeline>(std::uintptr_t{0x10000} + ++assigned);
            require(gpu.pipelines.insert(handle).second, "Overlapping primary owner");
            if (assigned == stop) throw Failure{};
        };
        auto group = [&](auto& array) { for (auto& p : array) assign(p); };
        auto& surface = view.surfaces;
        group(surface.opaque);
        group(surface.blend);
        group(surface.vertexColorBlend);
        group(surface.additive);
        group(surface.vertexColorAdditive);
        group(surface.multiply);
        group(surface.multiplyDepth);
        group(surface.tint);
        surface.ordered.resize(2);
        for (auto& stencil : surface.ordered) group(stencil.facing);
        for (auto& layer : surface.unlitEarly)
            for (auto& compare : layer) for (auto& colors : compare) group(colors);
        for (auto& compare : surface.history) for (auto& colors : compare) group(colors);
        auto& depth = view.depth;
        group(depth.overlay);
        group(depth.snapshotOnly);
        group(depth.snapshotCoverage);
        group(depth.snapshotPrefill);
        group(depth.mainPrefill);
        group(depth.snapshotCovered);
        group(depth.mainCovered);
        for (auto& role : depth.reference) group(role);
        for (auto& role : depth.visibility) group(role);
        for (auto& role : depth.outline) group(role);
        auto& outline = view.outline;
        assign(outline.normal);
        assign(outline.mirrored);
        assign(outline.depth);
        assign(outline.depthMirrored);
        assign(outline.mask);
        assign(outline.maskMirrored);
        assign(outline.maskDoubleSided);
        group(outline.maskCoverage);
        group(outline.coverage);
        group(outline.depthCoverage);
        group(outline.resolvedColor);
        group(outline.resolvedCoverage);
        auto& shadow = view.shadows;
        assign(shadow.shaded);
        assign(shadow.depth);
        assign(shadow.coverage);
        assign(shadow.object);
        assign(shadow.objectDepth);
        assign(shadow.objectCoverage);
        assign(view.background);
        assign(view.resolve);
    };
    const auto clean = [&] {
        require(gpu.pipelines.empty() && !gpu.layoutCount && !gpu.duplicate && !gpu.earlyLayout,
                "Resource leak, duplicate release or premature layout retirement");
    };
    {
        Resources owner;
        for (stop = 1; stop <= total; ++stop) {
            assigned = 0;
            reject([&]{ owner.build(gpu, populate); });
            require(!owner.ready() && !owner.view().layout && !owner.view().resolve, "Partial batch escaped");
            clean();
        }
        stop = 0;
        assigned = 0;
        reject<std::logic_error>([&]{
            owner.build(gpu,[&](auto& view) {
                populate(view);
                require(!owner.ready() && !owner.view().layout, "Reentrant publication");
                owner.build(gpu,populate);
            });
        });
        clean();
        for (unsigned slot : {0U,1U,0U}) {
            assigned = 0;
            owner.build(gpu,populate);
            require(assigned == total && owner.ready() && owner.view().depth.visibility.at(slot).at(1) &&
                    owner.view().surfaces.ordered.size() == 2, "Incomplete view");
            const auto layout = owner.view().layout;
            reject<std::logic_error>([&]{ owner.build(gpu,populate); });
            require(owner.view().layout == layout && gpu.pipelines.size() == total, "Reentry replaced resident handles");
            owner.reset();
            owner.reset();
            require(!owner.ready() && !owner.view().layout && !owner.view().resolveLayout &&
                    owner.view().surfaces.ordered.empty(), "View after reset");
            clean();
        }
        assigned = 0;
        owner.build(gpu,populate);
    }
    clean();
}

void missingLayout(const std::string& directory, bool indexed) {
    Probe gpu;
    Resources owner;
    SceneMaterialSampling sampling;
    RenderContext context;
    context.rhi = &gpu;
    context.shaderDirectory = directory;
    context.bindlessTextures = indexed;
    LoadedAsset source;
    auto& material = source.materials.emplace_back();
    material.materialFeatures = MaterialFeatureMirroredCoarseUv;
    material.materialProfileVersion = 2;
    SceneMaterialSampling::Setup setup{};
    setup.frameCount = 2;
    setup.bindless = indexed;
    const Registry::Programs programs{directory,indexed,false,false,false,false,false,false};
    const Registry::Raster raster{reinterpret_cast<VkRenderPass>(std::uintptr_t{42}),VK_SAMPLE_COUNT_1_BIT,2,false,true,true};
    const auto recycled = reinterpret_cast<VkPipeline>(std::uintptr_t{0xa004});
    gpu.prepareSets();
    VkPipeline lastVariant{};
    for (unsigned attempt : {0U,1U,2U}) {
        gpu.recycle = recycled;
        gpu.retired.clear();
        VkPipeline variant{};
        const auto run = [&] {
            owner.build(gpu,[&](Resources::View& view) {
                Registry::Preparation epoch(sampling,context,setup,{&source});
                {
                    Registry batch(gpu,sampling,programs,raster,nullptr);
                    if (attempt != 0) view.layout = batch.createLayout(gpu.expected,80);
                    batch.createFacing(view.surfaces.opaque,batch.material(view.layout));
                    if (attempt == 1) view.resolve = batch.createResolve({});
                    variant = sampling.materialUvPipeline(material,recycled);
                    require(variant && variant != lastVariant && gpu.pipelines.count(variant), "Stale mirrored handle");
                }
                Resources::validate(view);
                epoch.complete();
            });
        };
        if (attempt < 2) reject<std::logic_error>(run);
        else {
            run();
            require(owner.ready() && owner.view().surfaces.opaque.front() == recycled, "Valid retry failed");
            sampling.reset();
            owner.reset();
        }
        const auto original = std::find(gpu.retired.begin(),gpu.retired.end(),recycled);
        const auto derivative = std::find(gpu.retired.begin(),gpu.retired.end(),variant);
        require(original != gpu.retired.end() && derivative < original, "Primary retired before derivative");
        require(gpu.pipelines.empty() && gpu.modules.empty() && !gpu.layoutCount && !gpu.earlyLayout &&
                !gpu.duplicate && !owner.ready() && !sampling.needsUv(), "Layout failure retained resources");
        reject<std::logic_error>([&]{ (void)sampling.materialUvPipeline(material,recycled); });
        lastVariant = variant;
    }
    gpu.releaseSets();
}

} // namespace

int main(int argc, char** argv) try {
    require(argc == 2, "Expected shader directory");
    residentLifecycle();
    for (bool indexed : {false,true}) {
        missingLayout(argv[1],indexed);
        exercise(argv[1],indexed);
        for (const bool objectShadows : {false, true}) surfaceRollback(argv[1], indexed, objectShadows);
        for (bool shadow : {false,true}) mirroredRollback(argv[1],indexed,shadow);
    }
    std::cout << "156 staged failures, reentry, missing layouts, repeated reset and recycled UV keys passed\n";
    std::cout << "48 surface pipeline interruptions and both stencil budgets passed\n";
    std::cout << "16 shader interruptions, 2 layout interruptions, 6 rebuilds and 66 pipeline interruptions and 4 recycled-handle rollbacks passed\n";
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
