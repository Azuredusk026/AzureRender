#include "rhi/VulkanPipelineCache.hpp"
#include "resources/BinaryFile.hpp"
#include "resources/ResourceLocator.hpp"
#include "render/RenderViewService.hpp"
#include "render/RecordingWorkerPool.hpp"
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
std::vector<unsigned char> render(test::VulkanComputeFixture& host,rhi::IRhi& backend,const std::filesystem::path& shaders){
    RenderContext base;base.rhi=&backend;base.allocator=&host.allocator;base.device=host.device;base.physicalDevice=host.physical;
    base.graphicsQueue=host.queue;base.commandPool=host.pool;base.graphicsQueueFamily=host.family;base.descriptorLimits=host.properties.limits;
    base.renderExtent=base.swapchainExtent={96,64};base.shadowMapSize=128;base.sceneColorFormat=VK_FORMAT_R16G16B16A16_SFLOAT;
    base.depthFormat=base.shadowFormat=VK_FORMAT_D32_SFLOAT;base.normalFormat=VK_FORMAT_R8G8B8A8_UNORM;base.shaderDirectory=shaders.u8string();base.cullingEnabled=false;
    ResourceLocator locator;base.rampAtlasPath=locator.rampAtlas().u8string();
    RenderViewService service(base,[](const std::string&){return std::make_unique<CharacterSceneRenderer>();},[&]{vkDeviceWaitIdle(host.device);});
    RenderViewDescriptor descriptor;descriptor.rendererId="character";descriptor.extent={96,64};descriptor.settings.antiAliasing=0;
    descriptor.settings.faceSdfFeature=descriptor.settings.showcasePlatformFeature=false;descriptor.settings.characterPresentation.platformEnabled=false;descriptor.settings.innerOutlineEnabled=false;
    descriptor.cameraPosition={2,1,3};descriptor.cameraTarget={0,0,0};descriptor.settings.cameraView=CameraViewDescriptor{};
    descriptor.settings.cameraView->position=descriptor.cameraPosition;descriptor.settings.cameraView->target=descriptor.cameraTarget;
    descriptor.scene.resources.push_back({"asset",locator.publicAsset("scene_inspector/assets/cube.gltf").u8string()});scene::SceneNodeDesc node;node.id="object";node.resourceId="asset";descriptor.scene.nodes.push_back(node);
    const auto handle=service.create(descriptor);service.request(handle);SceneFrameData frame;RenderGraph graph;service.schedule(graph,frame,base,1);
    std::string error;require(graph.compile(error),error.c_str());host.submit([&](rhi::ICommandRecorder& commands,VkCommandBuffer){graph.execute(&commands);});
    require(service.submitted(1),"Cached graphics view must receive a submission");service.complete(1);auto pixels=service.readPixels(handle);
    service.clear();service.complete(1);require(pixels.size()==96*64*4,"Cached graphics readback must be complete");return pixels;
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
    const auto set=backend.createDescriptorSetLayout({{0,VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,1,VK_SHADER_STAGE_COMPUTE_BIT},{1,VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,1,VK_SHADER_STAGE_COMPUTE_BIT}});
    const auto layout=backend.createPipelineLayout(set,nullptr);const auto shader=backend.createShaderModule(code);
    const auto make = [&](std::size_t) { return backend.createComputePipeline({shader,layout}); };
    const auto release = [&](VkPipeline value) { backend.destroyPipeline(value); };
    if (pool) {
        const auto key = [](std::size_t i) { return i; };
        for (auto value : rhi::createPipelineBatch(*pool, 16, key, make, release)) release(value);
    } else release(make(0));
    backend.destroyShaderModule(shader);backend.destroyPipelineLayout(layout);backend.destroyDescriptorSetLayout(set);
    return backend.pipelineCacheUsage();
}
}
int main(int argc,char** argv)try{
    if(argc!=3)throw std::runtime_error("Expected shader and dedicated cache directory");
    checkBatchFailure();
    ResourceLocator locations;
    if(locations.installationRoot().empty())
        require(locations.generatedCacheDirectory("one/project.azureproject")==locations.generatedCacheDirectory("two/project.azureproject"),"Development projects must share the bounded cache pool");
    test::VulkanComputeFixture host(true);const auto code=readBinaryFile(argv[1]);const std::filesystem::path root=argv[2];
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
        require(usage.requests == 16 && usage.hits <= usage.requests, "Count concurrent cache requests");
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
        require(render(host,cached,std::filesystem::path(argv[1]).parent_path())==control,"Cached graphics must preserve independently rendered pixels");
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
    require(!host.errors.load(),"Cached pipeline creation must keep Vulkan validation clean");
    require(!host.allocator.statistics().liveBuffers&&!host.allocator.statistics().liveImages,"Cache checks must release all allocations");
    std::cout<<"Device="<<host.properties.deviceName<<" saved="<<saved<<" loaded="<<loaded<<" applicationHits="<<hits<<" graphicsPixelsEqual=true\n";
    return 0;
}catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}
