#include "rhi/VulkanPipelineCache.hpp"
#include "assets/GltfLoader.hpp"
#include "resources/BinaryFile.hpp"
#include "resources/ResourceLocator.hpp"
#include "render/RenderViewService.hpp"
#include "render/RecordingWorkerPool.hpp"
#include "render/SampledTextureCache.hpp"
#include "scenes/CharacterSceneRenderer.hpp"
#include "support/VulkanComputeFixture.hpp"
#include <array>
#include <atomic>
#include <filesystem>
#include <chrono>
#include <thread>
#include <fstream>
#include <iostream>
#include <stdexcept>
using namespace azurerender;
namespace {
void require(bool value,const char* message){if(!value)throw std::runtime_error(message);}
void checkBatchFailure() {
    RecordingWorkerPool workers(3);
    std::array<int, 8> handles{};
    std::array<unsigned, 8> releases{};
    const auto owner = std::this_thread::get_id();
    const auto handle = [&](std::size_t i) { return reinterpret_cast<VkPipeline>(&handles[i]); };
    const auto program = [](std::size_t i) { return i % 4; };
    const auto destroy = [&](VkPipeline value) {
        require(std::this_thread::get_id() == owner, "Only the owner may reclaim the batch");
        ++releases[reinterpret_cast<int*>(value) - handles.data()];
    };
    for (const auto failed : {0u, 5u}) {
        releases.fill(0);
        bool rejected = false;
        try {
            rhi::createPipelineBatch(workers, handles.size(), program, [&](std::size_t i) {
                if (i == failed) throw std::runtime_error("pipeline failure");
                return handle(i);
            }, destroy);
        } catch (const std::runtime_error& e) { rejected = std::string(e.what()) == "pipeline failure"; }
        require(rejected, "Creation must propagate caller and worker failures");
        for (std::size_t i = 0; i < handles.size(); ++i) {
            const bool skipped = program(i) == program(failed) && i >= failed;
            require(releases[i] == (skipped ? 0u : 1u), "Release all successful creations exactly once");
        }
    }
    releases.fill(0);
    std::array<std::atomic<unsigned>, 4> visits{};
    for (auto& count : visits) count = 0;
    const auto complete = rhi::createPipelineBatch(workers, handles.size(), program, [&](std::size_t i) {
        require(visits[program(i)]++ == i / 4, "Compile each program in request order");
        return handle(i);
    }, destroy);
    for (std::size_t i = 0; i < handles.size(); ++i)
        require(complete.at(i) == handle(i) && !releases[i], "Preserve order and transfer ownership");
    require(rhi::createPipelineBatch(workers, 0, program, handle, destroy).empty(), "Empty batch");
}
using Clock = std::chrono::steady_clock;
void checkTextureLifetime(test::VulkanComputeFixture& host) {
    const auto initial = host.allocator.statistics();
    SampledTextureCache textures(host.allocator, *host.backend);
    SampledTextureUpload request;
    request.width = 17;
    request.height = 7;
    request.mipLevels = 5;
    const std::vector<std::uint8_t> pixels(request.width * request.height * 4, 183);
    for (bool cancel : {true, false}) {
        require(textures.beginStreaming(113), "Vulkan device must support streaming");
        const auto first = textures.acquire(pixels, request);
        require(first.view == textures.acquire(pixels, request).view, "Share pending textures");
        textures.seal();
        std::size_t transferred = 0;
        const auto start = Clock::now();
        for (;;) {
            std::size_t bytes = 0;
            if (textures.pumpStreaming(true, bytes)) break;
            require(Clock::now() - start < std::chrono::seconds(10), "Stalled texture fence");
            require(bytes <= 113 && bytes % 4 == 0, "Texture upload split a texel");
            transferred += bytes;
            if (cancel && bytes) break;
            if (!bytes) std::this_thread::yield();
        }
        require(transferred == (cancel ? 112 : pixels.size()), "Wrong pending upload extent");
        textures.clear();
        const auto current = host.allocator.statistics();
        require(initial.liveBuffers == current.liveBuffers && initial.liveImages == current.liveImages,
                "Cancelling an upload must retire staging and destination allocations");
    }
}

struct Startup {
    Clock::time_point start;
    bool stream = true;
    double firstFrameMs = 0;
    std::size_t uploads = 0, totalBytes = 0, peakBytes = 0;
};
std::vector<unsigned char> render(test::VulkanComputeFixture& host,rhi::IRhi& backend,
                                  const std::filesystem::path& shaders, Startup* startup = nullptr,
                                  bool prewarm = false) {
    RecordingWorkerPool preparation(3);
    RenderContext base;base.rhi=&backend;base.allocator=&host.allocator;base.device=host.device;base.physicalDevice=host.physical;
    base.preparationWorkers = &preparation;
    base.graphicsQueueFamily=host.family;base.descriptorLimits=host.properties.limits;
    base.renderExtent=base.swapchainExtent={96,64};base.shadowMapSize=128;base.sceneColorFormat=VK_FORMAT_R16G16B16A16_SFLOAT;
    base.depthFormat=base.shadowFormat=VK_FORMAT_D32_SFLOAT;base.normalFormat=VK_FORMAT_R8G8B8A8_UNORM;base.shaderDirectory=shaders.u8string();base.cullingEnabled=false;
    ResourceLocator locator;base.rampAtlasPath=locator.rampAtlas().u8string();
    RenderViewService service(base,[](const std::string&){return std::make_unique<CharacterSceneRenderer>();},
                              [] { throw std::logic_error("Fixture left a pending view"); });
    RenderViewDescriptor descriptor;descriptor.rendererId="character";descriptor.extent={96,64};descriptor.settings.antiAliasing=0;
    descriptor.settings.faceSdfFeature=descriptor.settings.showcasePlatformFeature=false;descriptor.settings.characterPresentation.platformEnabled=false;descriptor.settings.innerOutlineEnabled=false;
    descriptor.cameraPosition={2,1,3};descriptor.cameraTarget={0,0,0};descriptor.settings.cameraView=CameraViewDescriptor{};
    descriptor.settings.cameraView->position=descriptor.cameraPosition;descriptor.settings.cameraView->target=descriptor.cameraTarget;
    descriptor.scene.resources.push_back({"asset",locator.publicAsset("scene_inspector/assets/cube.gltf").u8string()});scene::SceneNodeDesc node;node.id="object";node.resourceId="asset";descriptor.scene.nodes.push_back(node);
    RenderViewHandle handle;
    if (startup) {
        constexpr std::size_t budget = 256 * 1024 - 4;
        descriptor.textureUploadBytesPerFrame = startup->stream ? budget : 0;
        const auto source = std::filesystem::u8path(descriptor.scene.resources.front().path).generic_u8string();
        auto mesh = std::make_shared<LoadedAsset>(loadGltfAsset(source));
        for (auto& material : mesh->materials) {
            material.baseColorWidth = 1025;
            material.baseColorHeight = 513;
            material.baseColorPixels.resize(1025 * 513 * 4);
            for (std::size_t i = 0; i < material.baseColorPixels.size(); ++i)
                material.baseColorPixels[i] = static_cast<unsigned char>(i % 4 == 3 ? 255 : (i * 31 + i / 103) % 256);
        }
        std::map<std::string, std::shared_ptr<const LoadedAsset>> meshes{{source, mesh}};
        handle = service.createDeferred(descriptor);
        while (!service.prepare(handle, &meshes, 2.0, true)) {
            require(Clock::now() - startup->start < std::chrono::seconds(120), "Deferred view stalled");
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        const auto status = service.describe(handle);
        startup->uploads = status.at("textureUploadFrames");
        startup->totalBytes = status.at("textureUploadBytes");
        startup->peakBytes = status.at("peakTextureUploadBytes");
        if (startup->stream)
            require(startup->uploads >= 9 && startup->totalBytes >= 1025 * 513 * 4 &&
                    startup->peakBytes <= budget, "Large textures must cross frame boundaries");
    } else if (prewarm) {
        const auto start = Clock::now();
        handle = service.createDeferred(descriptor);
        while (!service.prepare(handle, nullptr, 2.0, true)) {
            require(Clock::now() - start < std::chrono::seconds(120), "Deferred glTF prewarm stalled");
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        require(service.describe(handle).at("textureUploadBytes") > 0, "Missing streaming material uploads");
    } else {
        handle = service.create(descriptor);
    }
    service.request(handle);SceneFrameData frame;RenderGraph graph;service.schedule(graph,frame,base,1);
    std::string error;require(graph.compile(error),error.c_str());host.submit([&](rhi::ICommandRecorder& commands,VkCommandBuffer){graph.execute(&commands);});
    require(service.submitted(1),"Cached graphics view must receive a submission");service.complete(1);
    if (startup) startup->firstFrameMs = std::chrono::duration<double, std::milli>(Clock::now() - startup->start).count();
    auto pixels=service.readPixels(handle);
    service.clear();service.complete(1);require(pixels.size()==96*64*4,"Cached graphics readback must be complete");return pixels;
}
void prepareCompute(rhi::VulkanRhi& backend, const std::vector<char>& code, RecordingWorkerPool* pool = nullptr) {
    const auto set=backend.createDescriptorSetLayout({{0,VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,1,VK_SHADER_STAGE_COMPUTE_BIT},{1,VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,1,VK_SHADER_STAGE_COMPUTE_BIT}});
    const auto layout=backend.createPipelineLayout(set,nullptr);const auto shader=backend.createShaderModule(code);
    const auto make = [&](std::size_t) { return backend.createComputePipeline({shader,layout}); };
    const auto release = [&](VkPipeline value) { backend.destroyPipeline(value); };
    if (pool) {
        const auto key = [](std::size_t i) { return i; };
        for (auto value : rhi::createPipelineBatch(*pool, 16, key, make, release)) release(value);
    } else release(make(0));
    backend.destroyShaderModule(shader);backend.destroyPipelineLayout(layout);backend.destroyDescriptorSetLayout(set);
}
rhi::VulkanRhi::CacheUsage create(test::VulkanComputeFixture& host,rhi::VulkanPipelineCache& cache,const std::vector<char>& code,bool checkpoint=false,RecordingWorkerPool* pool=nullptr){
    rhi::VulkanRhiOptions options;
    options.pipelineCache = cache.handle();
    options.loadedCacheBytes = cache.statistics().loadedBytes;
    rhi::VulkanRhi backend(host.device, host.physical, host.queue, host.pool, host.allocator, options);
    require(backend.startedWithEmptyPipelineCache() == (cache.handle() && cache.statistics().loadedBytes == 0),
            "Only an accepted empty cache selects cold creation");
    if (checkpoint) {
        backend.enablePipelineCacheCheckpoints(cache, std::chrono::milliseconds(1));
        std::this_thread::sleep_for(std::chrono::milliseconds(3));
    }
    prepareCompute(backend, code, pool);
    return backend.pipelineCacheUsage();
}

void measureStartup(const std::filesystem::path& shaders, const std::filesystem::path& root,
                    const std::string& mode) {
    Startup startup{Clock::now(), mode != "sync"};
    test::VulkanComputeFixture host(true);
    const auto profile = rhi::shaderCacheProfile(shaders, rhi::PipelineCacheVariant{false, false});
    require(profile.has_value(), "Missing shader manifest");
    const auto reference = root / "frame.rgba";
    {
        rhi::VulkanPipelineCache cache(host.device, host.physical, root, {}, *profile);
        const auto loaded = cache.statistics().loadedBytes;
        require(cache.handle() && (mode == "cold" ? loaded == 0 : loaded > 0), "Unexpected startup cache state");
        rhi::VulkanRhiOptions options;
        options.pipelineCache = cache.handle();
        options.loadedCacheBytes = loaded;
        options.enabledFeatures = host.enabledFeatures;
        rhi::VulkanRhi backend(host.device, host.physical, host.queue, host.pool, host.allocator, options);
        prepareCompute(backend, readBinaryFile((shaders / "shadow_bounds.comp.spv").string()));
        const auto pixels = render(host, backend, shaders, &startup);
        const auto usage = backend.pipelineCacheUsage();
        require(usage.graphics && usage.compute && usage.creationNs &&
                usage.graphics + usage.compute + usage.localRead == usage.requests, "Missing RHI creation statistics");
        require(cache.flush(), "Cannot persist startup PSOs");
        if (mode == "cold") {
            std::ofstream output(reference, std::ios::binary);
            output.write(reinterpret_cast<const char*>(pixels.data()), pixels.size());
            require(output.good(), "Cannot store reference pixels");
        } else {
            std::ifstream input(reference, std::ios::binary);
            const std::vector<unsigned char> control{std::istreambuf_iterator<char>(input), {}};
            require(control == pixels, "First frame differs across processes");
        }
        std::cout << nlohmann::json{{"mode", mode}, {"device", host.properties.deviceName},
            {"driver", host.properties.driverVersion}, {"profile", *profile}, {"loaded", loaded},
            {"stored",cache.statistics().writtenBytes}, {"requests",usage.requests}, {"hits",usage.hits},
            {"graphics",usage.graphics}, {"compute",usage.compute}, {"feedback",usage.feedback},
            {"creationMs",usage.creationNs / 1.e6}, {"firstFrameMs",startup.firstFrameMs},
            {"uploadFrames",startup.uploads}, {"uploadBytes",startup.totalBytes},
            {"peakBytes",startup.peakBytes}, {"pixels",pixels.size()/4}}.dump() << '\n';
    }
    require(!host.allocator.statistics().liveBuffers && !host.allocator.statistics().liveImages, "Startup leak");
    host.close();
    require(!host.errors.load(), "Validation failure during startup or shutdown");
    std::cout << "validationErrors=0 liveBuffers=0 liveImages=0\n";
}
}
int main(int argc,char** argv)try{
    if (argc == 4) {
        const std::string mode = argv[3];
        require(mode == "cold" || mode == "warm" || mode == "sync", "Expected cold, warm or sync");
        measureStartup(std::filesystem::path(argv[1]).parent_path(), argv[2], mode);
        return 0;
    }
    if(argc!=3)throw std::runtime_error("Expected shader and dedicated cache directory");
    checkBatchFailure();
    ResourceLocator locations;
    if(locations.installationRoot().empty())
        require(locations.generatedCacheDirectory("one/project.azureproject")==locations.generatedCacheDirectory("two/project.azureproject"),"Development projects must share the bounded cache pool");
    test::VulkanComputeFixture host(true);const auto code=readBinaryFile(argv[1]);const std::filesystem::path root=argv[2];
    checkTextureLifetime(host);
    const auto profile=rhi::shaderCacheProfile(std::filesystem::path(argv[1]).parent_path());require(profile.has_value(),"Program catalogue must have a bounded cache profile");
    {
        const auto directory = root / "checkpoint";
        rhi::VulkanPipelineCache owner(host.device,host.physical,directory,{},*profile);
        rhi::VulkanRhiOptions options;
        options.pipelineCache = owner.handle();
        rhi::VulkanRhi probe(host.device, host.physical, host.queue, host.pool, host.allocator, options);
        require(!probe.startedWithEmptyPipelineCache(), "A borrowed cache with unknown contents must preserve the default path");
        rhi::VulkanPipelineCache other(host.device,host.physical,directory,{},*profile+1);
        bool rejected = false;
        try { probe.enablePipelineCacheCheckpoints(other, std::chrono::seconds(1)); }
        catch (const std::invalid_argument&) { rejected = true; }
        require(rejected, "A checkpoint must belong to its pipeline cache");
        rejected = false;
        try { probe.enablePipelineCacheCheckpoints(owner, std::chrono::milliseconds(0)); }
        catch (const std::invalid_argument&) { rejected = true; }
        require(rejected, "Checkpoint interval must be positive");
        const auto first = create(host,owner,code,true);
        std::cout << "Checkpoint loaded=" << owner.statistics().loadedBytes
                  << " written=" << owner.statistics().writtenBytes << " hits=" << first.hits << '\n';
        require(first.requests == 1, "A checkpoint probe must create a compute pipeline");
        if (first.hits) {
            require(!owner.statistics().writtenBytes, "A warm probe must not write a checkpoint");
        } else {
            require(owner.statistics().writtenBytes >= 32, "A cold miss must persist before shutdown");
            rhi::VulkanPipelineCache resumed(host.device,host.physical,directory,{},*profile);
            require(resumed.statistics().loadedBytes == owner.statistics().writtenBytes, "Resume a live checkpoint");
            const auto second = create(host,resumed,code,true);
            if (second.hits == second.requests)
                require(!resumed.statistics().writtenBytes, "Full cache hits must not rewrite a checkpoint");
        }
    }
    {
        RecordingWorkerPool workers(3);
        const auto directory = root / "concurrent";
        rhi::VulkanPipelineCache owner(host.device,host.physical,directory,{},*profile);
        const auto usage = create(host,owner,code,true,&workers);
        require(usage.requests == 16 && usage.hits <= usage.requests && usage.compute == 16 && usage.creationNs,
                "Count concurrent cache requests");
        if (usage.hits == usage.requests)
            require(!owner.statistics().writtenBytes, "Concurrent full hits must skip checkpoints");
        else require(owner.statistics().writtenBytes >= 32, "Persist concurrent misses");
        require(owner.flush(), "Flush after all creators join");
        rhi::VulkanPipelineCache resumed(host.device,host.physical,directory,{},*profile);
        require(resumed.statistics().loadedBytes == owner.statistics().writtenBytes, "Reload concurrent cache");
    }
    std::filesystem::path cacheFile;std::uint64_t saved=0,loaded=0,hits=0;
    {
        rhi::VulkanPipelineCache cache(host.device,host.physical,root,{},*profile);require(cache.handle()!=VK_NULL_HANDLE,"Device cache must initialize");
        require(create(host,cache,code).requests==1,"RHI must record a cached creation request");
        require(!cache.statistics().writtenBytes,"Default creation must leave persistence to shutdown");
        require(cache.flush(),"Device cache must persist");saved=cache.statistics().writtenBytes;cacheFile=cache.file();
    }
    {
        rhi::VulkanPipelineCache cache(host.device,host.physical,root,{},*profile);loaded=cache.statistics().loadedBytes;
        require(loaded==saved&&loaded>=32,"A new cache owner must load the persisted driver payload");
        const auto usage=create(host,cache,code);require(usage.requests==1,"Reloaded cache must reach pipeline creation");hits=usage.hits;
        const auto control=render(host,*host.backend,std::filesystem::path(argv[1]).parent_path());
        rhi::VulkanRhiOptions options;
        options.pipelineCache = cache.handle();
        rhi::VulkanRhi cached(host.device, host.physical, host.queue, host.pool, host.allocator, options);
        cached.enablePipelineCacheCheckpoints(cache, std::chrono::milliseconds(500));
        require(render(host,cached,std::filesystem::path(argv[1]).parent_path(),nullptr,true)==control,
                "Cached asynchronous glTF load must preserve independently rendered pixels");
        require(cached.pipelineCacheUsage().requests>0,"Graphics requests must use the cache-enabled RHI");
        require(cache.flush(),"Reloaded cache must remain writable");
    }
    {
        rhi::VulkanPipelineCache fresh(host.device,host.physical,root,{},*profile+1);
        require(fresh.file()!=cacheFile&&fresh.handle()!=VK_NULL_HANDLE,"Another program generation must have an independent usable cache");
        create(host,fresh,code);require(fresh.flush(),"Another generation must persist under the same pool");
        std::fstream file(cacheFile,std::ios::binary|std::ios::in|std::ios::out);file.seekg(-1,std::ios::end);char byte=0;file.read(&byte,1);byte^=1;file.seekp(-1,std::ios::end);file.write(&byte,1);require(bool(file),"Cache corruption control failed");
    }
    {
        rhi::VulkanPipelineCache cache(host.device,host.physical,root,{},*profile);
        require(cache.statistics().loadedBytes==0&&cache.handle()!=VK_NULL_HANDLE,"Damaged disk data must fall back to an empty device cache");
        create(host,cache,code);require(cache.flush(),"Fallback cache must recover persistent state");
    }
    for (const auto offset : {16, 52}) {
        {
            std::fstream file(cacheFile, std::ios::binary | std::ios::in | std::ios::out);
            file.seekg(offset);
            char byte{};
            file.read(&byte, 1);
            byte ^= 1;
            file.seekp(offset);
            file.write(&byte, 1);
            require(bool(file), "Cache mismatch injection failed");
        }
        rhi::VulkanPipelineCache rejected(host.device,host.physical,root,{},*profile);
        require(!rejected.statistics().loadedBytes && rejected.handle(), "Driver or shader manifest mismatch accepted");
        create(host, rejected, code);
        require(rejected.flush(), "Cannot repair a mismatched generation");
        rhi::VulkanPipelineCache repaired(host.device,host.physical,root,{},*profile);
        require(repaired.statistics().loadedBytes == rejected.statistics().writtenBytes &&
                !std::filesystem::exists(cacheFile.string()+".tmp"), "Atomic cache repair did not survive reopen");
    }
    require(!host.allocator.statistics().liveBuffers&&!host.allocator.statistics().liveImages,"Cache checks must release all allocations");
    host.close();
    require(!host.errors.load(),"Cached pipeline creation must keep Vulkan validation clean");
    std::cout<<"Device="<<host.properties.deviceName<<" saved="<<saved<<" loaded="<<loaded<<" applicationHits="<<hits<<" graphicsPixelsEqual=true\n";
    return 0;
}catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}
