#include "render/scene_passes/StaticDepthIndices.hpp"
#include "render/scene_passes/SceneMeshStore.hpp"
#include "rhi/NullRhi.hpp"
#include "scenes/CharacterSceneRenderer.hpp"
#include "assets/GltfLoader.hpp"
#include "render/RenderSettings.hpp"

#include <algorithm>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <thread>

using namespace azurerender;

namespace {
void check(bool value, const char* message) {
    if (!value) throw std::runtime_error(message);
}

template<class E, class F>
void expect(F operation) {
    try { operation(); } catch (const E&) { return; }
    throw std::runtime_error("Expected operation to fail");
}

void staticDepthStream() {
    LoadedAsset mesh;
    mesh.vertices.resize(8192);
    mesh.indices.resize(3 * mesh.vertices.size());
    for (std::size_t i = 0; i < mesh.indices.size(); ++i)
        mesh.indices[i] = static_cast<std::uint32_t>(i % mesh.vertices.size());
    mesh.materials.resize(1);
    AssetPrimitive primitive{};
    primitive.materialIndex = 0;
    primitive.indexCount = static_cast<std::uint32_t>(mesh.indices.size());
    mesh.primitives.push_back(primitive);

    const auto count = primitive.indexCount;
    const auto bytes = count * sizeof(std::uint32_t);
    const auto stream = depth_index::build(mesh);
    check(stream.size() == count * 2 && std::equal(mesh.indices.begin(), mesh.indices.end(), stream.begin()),
          "Color and depth draws must share the original prefix");
    check(std::all_of(stream.begin() + count, stream.end(), [](auto index) { return index == 0; }),
          "Equal static positions must share the depth vertex");
    primitive.firstIndex = 3;
    primitive.indexCount -= 3;
    check(depth_index::first(mesh, primitive, bytes * 2, true) == count + 3 &&
          depth_index::first(mesh, primitive, bytes * 2, false) == 3 &&
          depth_index::first(mesh, primitive, bytes, true) == 3, "Invalid depth index selection");
    ++primitive.indexCount;
    check(depth_index::first(mesh, primitive, bytes * 2, true) == 3, "Invalid span selected the depth stream");

    mesh.vertices[1].position[0] = 1;
    mesh.vertices[2].weights[0] = .5F;
    const auto checked = depth_index::build(mesh);
    check(checked.size() == count * 2 && checked[count + 1] == 1 && checked[count + 2] == 2,
          "Distinct geometry must keep its original index");
    mesh.vertices[1].position[0] = std::numeric_limits<float>::infinity();
    check(depth_index::build(mesh).empty(), "Non-finite positions are ineligible");
    mesh.vertices[1].position[0] = 0;
    mesh.materials[0].coverageTexture.present = true;
    check(depth_index::build(mesh).empty(), "Texture coverage requires the original stream");
    mesh.materials[0].coverageTexture.present = false;
    mesh.hasSkin = true;
    check(depth_index::build(mesh).empty(), "Skinned vertices must preserve identity");
    mesh.hasSkin = false;
    mesh.indices.back() = 8192;
    check(depth_index::build(mesh).empty(), "Invalid vertex must reject the entire stream");
    mesh.indices.back() = 8191;
    check(depth_index::withinBudget(2097152, 1) && !depth_index::withinBudget(2097153, 1) &&
          depth_index::withinBudget(1048576, 8) && !depth_index::withinBudget(1048577, 8) &&
          !depth_index::withinBudget(1, 0), "Depth stream allocation limits");

    rhi::NullGpuAllocator allocator;
    for (const auto expected : {1u, 342u}) {
        SceneMeshStore store(allocator, [](const auto&, const auto&, VkDeviceSize) {}, expected);
        store.upload(0, mesh);
        check(store.at(0).indices.size == (expected == 1 ? bytes * 2 : bytes), "Depth stream residency");
        store.clear();
        check(!allocator.statistics().liveBuffers, "Depth stream retirement");
    }
}

void lightmapTransfer() {
    rhi::NullGpuAllocator allocator;
    LoadedAsset asset;
    asset.vertices.resize(3);
    asset.indices = {0,1,2};
    asset.texcoord1 = {{0,0},{1,1},{.5F,.5F}};
    asset.vertexColors.resize(3, {.1F,.2F,.3F,.4F});
    auto& primitive = asset.primitives.emplace_back();
    primitive.hasTexcoord1 = true;
    primitive.indexCount = 3;
    auto& material = asset.materials.emplace_back();
    material.lightmap.emplace().scaleOffset = {.5F,.75F,.25F,.125F};
    material.textureSettings[4].usage = "linear";
    material.textureSettings[4].wrapU = material.textureSettings[4].wrapV = "clamp";
    SceneMeshStore store(allocator, [](const auto& src, const auto& dst, VkDeviceSize size) {
        std::memcpy(dst.mapped, src.mapped, static_cast<std::size_t>(size));
    }, 1);
    asset.vertices[0].browMask = 1;
    expect<std::invalid_argument>([&]{ store.upload(0,asset); });
    check(!allocator.statistics().liveBuffers,"Rejected lightmap leaked staging resources");
    asset.vertices[0].browMask = 0;
    store.upload(0,asset);
    const auto& streams = store.at(0);
    const auto* bytes = static_cast<const unsigned char*>(streams.vertices.mapped);
    for (std::size_t i = 0; i < 3; ++i) {
        std::uint32_t bits;
        std::memcpy(&bits, bytes + i * sizeof(AssetVertex) + offsetof(AssetVertex,browMask), sizeof(bits));
        bits -= 0x80800000U;
        check((bits & 32767U) == std::array<unsigned,3>{8192,24575,16384}[i] &&
              (bits >> 15) == std::array<unsigned,3>{4096,28671,16384}[i], "Atlas scale/offset was lost");
    }
    check(asset.vertices[0].browMask == 0 && std::memcmp(streams.colors.mapped, asset.vertexColors.data(),
          3 * sizeof(std::array<float,4>)) == 0, "GPU packing modified the CPU stream or COLOR_0");
}

void ownership() {
    rhi::NullGpuAllocator allocator;
    LoadedAsset asset;
    asset.vertices.resize(3);
    asset.indices = {0, 1, 2};
    asset.vertexColors.resize(3, {0.F, 1.F, 0.F, 1.F});
    const auto bytes = 3 * sizeof(AssetVertex) + 3 * sizeof(std::uint32_t);
    const auto colored = bytes + 3 * sizeof(std::array<float,4>);
    const auto white = sizeof(std::array<float,4>);
    const auto live = [&](unsigned count, VkDeviceSize size) {
        const auto& stats = allocator.statistics();
        check(stats.liveBuffers == count && stats.liveBufferBytes == size, "Unexpected mesh residency");
    };
    int failCopy = -1;
    const auto copy = [&](const rhi::GpuBuffer& src, const rhi::GpuBuffer& dst, VkDeviceSize size) {
        check(src.usage == VK_BUFFER_USAGE_TRANSFER_SRC_BIT && (dst.usage & VK_BUFFER_USAGE_TRANSFER_DST_BIT),
              "Missing transfer usage");
        check(src.size == size && dst.size == size && src.mapped && dst.mapped, "Invalid transfer range");
        if (size == white) {
            const std::array<float,4> expected{1,1,1,1};
            check(std::memcmp(src.mapped, expected.data(), white) == 0, "Invalid white color");
        }
        if (failCopy == 0) throw std::runtime_error("Copy failed");
        if (failCopy > 0) --failCopy;
        std::memcpy(dst.mapped, src.mapped, static_cast<std::size_t>(size));
    };
    expect<std::invalid_argument>([&]{ SceneMeshStore invalid(allocator, {}, 1); });
    for (unsigned key : {0U, 1U}) {
        const int streams = key ? 3 : 4;
        for (int point = 0; point < 3 * streams; ++point) {
            SceneMeshStore meshes(allocator, copy, 2);
            if (key) meshes.upload(0, asset);
            const auto original = key ? meshes.at(0).vertices.buffer : VK_NULL_HANDLE;
            const auto previousWhite = meshes.white();
            if (point < 2 * streams) {
                allocator.allocationFailureAfter = point;
                expect<std::bad_alloc>([&]{ meshes.upload(key, asset); });
                allocator.allocationFailureAfter = -1;
            } else {
                failCopy = point - 2 * streams;
                expect<std::runtime_error>([&]{ meshes.upload(key, asset); });
                failCopy = -1;
            }
            live(key ? 4 : 0, key ? colored + white : 0);
            check(meshes.white() == previousWhite && (!key || meshes.at(0).vertices.buffer == original),
                  "Failure altered a published buffer");
            expect<std::out_of_range>([&]{ (void)meshes.at(key); });
            meshes.upload(key, asset);
            live(1 + 3 * (key + 1), white + colored * (key + 1));
            const auto& loaded = meshes.at(key);
            check((loaded.vertices.usage & VK_BUFFER_USAGE_STORAGE_BUFFER_BIT) &&
                  (loaded.vertices.usage & VK_BUFFER_USAGE_VERTEX_BUFFER_BIT) &&
                  (loaded.indices.usage & VK_BUFFER_USAGE_INDEX_BUFFER_BIT), "Missing mesh usage");
            check(meshes.colors(key) == loaded.colors.buffer && meshes.colors(key) != meshes.white(),
                  "Authored colors were replaced");
            check(std::memcmp(loaded.indices.mapped, asset.indices.data(), loaded.indices.size) == 0 &&
                  std::memcmp(loaded.colors.mapped, asset.vertexColors.data(), loaded.colors.size) == 0,
                  "Uploaded streams do not match the asset");
        }
        live(0, 0);
    }
    {
        SceneMeshStore* current = nullptr;
        bool tried = false;
        SceneMeshStore meshes(allocator, [&](const auto& src, const auto& dst, auto size) {
            if (!tried) {
                tried = true;
                expect<std::logic_error>([&]{ current->upload(0, asset); });
                expect<std::logic_error>([&]{ current->clear(); });
            }
            copy(src, dst, size);
        }, 2);
        current = &meshes;
        expect<std::logic_error>([&]{ meshes.upload(1, asset); });
        expect<std::out_of_range>([&]{ meshes.upload(2, asset); });
        asset.vertexColors.resize(2);
        expect<std::invalid_argument>([&]{ meshes.upload(0, asset); });
        live(0, 0);
        asset.vertexColors.clear();
        meshes.upload(0, asset);
        const auto first = &meshes.at(0);
        expect<std::logic_error>([&]{ meshes.upload(0, asset); });
        meshes.upload(1, asset);
        check(tried && first == &meshes.at(0), "Mesh address changed after publication");
        check(meshes.colors(0) && meshes.colors(0) == meshes.colors(1) &&
              meshes.colors(0) == meshes.white(), "Missing shared white fallback");
        live(5, 2 * bytes + white);
        std::cout << "Two meshes, shared white bytes=" << allocator.statistics().liveBufferBytes << '\n';
        meshes.clear();
        meshes.clear();
        check(meshes.empty() && !meshes.white(), "Retired handles remain visible");
        live(0, 0);
        meshes.upload(0, asset);
        live(3, bytes + white);
    }
    live(0, 0);
}

void staged(const std::filesystem::path& root, const char* shaders) {
    rhi::NullRhi backend;
    RenderContext context;
    context.rhi = &backend;
    context.allocator = &backend.allocator();
    context.shaderDirectory = shaders;
    context.rampAtlasPath = (root/"assets_public/toon_ramp_atlas.ppm").string();
    context.renderExtent = {256,192};
    context.bindlessTextures = context.computeSkinning = true;
    context.cullingEnabled = false;
    context.backgroundPipelinePreparation = true;
    auto& limits = context.descriptorLimits;
    limits.maxImageDimension2D = limits.maxPerStageResources = 4096;
    limits.maxPerStageDescriptorSamplers = limits.maxDescriptorSetSamplers = 4096;
    limits.maxPerStageDescriptorSampledImages = limits.maxDescriptorSetSampledImages = 4096;
    RenderSettings settings;
    settings.faceSdfFeature = settings.showcasePlatformFeature = false;
    context.renderSettings = &settings;
    for (const auto* letter : {"a", "b"}) {
        const auto id = std::string("surface-") + letter;
        const auto path = root/"assets_public/texture_sharing"/(std::string("material-") + letter + ".gltf");
        context.scene.resources.push_back({id, path.string()});
        scene::SceneNodeDesc node;
        node.id = node.resourceId = id;
        context.scene.nodes.push_back(node);
    }
    const auto retired = [&] {
        const auto& stats = backend.allocator().statistics();
        check(!stats.liveBuffers && !stats.liveImages && !stats.liveBufferBytes, "Staged load leaked allocations");
    };
    for (unsigned steps : {1U, 21U, 0U}) {
        CharacterSceneRenderer renderer;
        if (steps) {
            for (unsigned i = 0; i < steps; ++i)
                check(!renderer.prepareLoad(context, 0), "Material queue finished too soon");
            const auto& stats = backend.allocator().statistics();
            check(stats.liveBuffers >= (steps == 1 ? 3U : 5U), "Mesh upload missing at queue interruption");
            std::cout << "Interrupted after " << steps << " jobs, live bytes=" << stats.liveBufferBytes << '\n';
        } else {
            (void)renderer.prepareLoad(context, std::numeric_limits<double>::max());
        }
        renderer.onUnload(context);
        retired();
    }
    CharacterSceneRenderer renderer;
    for (int generation = 0; generation < 2; ++generation) {
        const auto limit = std::chrono::steady_clock::now() + std::chrono::seconds(15);
        while (!renderer.prepareLoad(context, 0)) {
            check(std::chrono::steady_clock::now() < limit, "Scene preparation stalled");
            std::this_thread::yield();
        }
        SceneFrameData frame;
        frame.renderSettings = &settings;
        frame.swapchainWidth = 256;
        frame.swapchainHeight = 192;
        std::uint64_t serial = 0;
        for (unsigned slot : {0U, 1U, 0U}) {
            frame.currentFrame = context.currentFrame = slot;
            renderer.updateFrame(frame);
            RenderGraph graph;
            SceneGraphResources resources{graph.addResource("color"), graph.addResource("depth"),
                                          graph.addResource("normal"), graph.addResource("shadow")};
            renderer.registerPasses(graph, resources, context);
            std::string error;
            if (!graph.compile(error)) throw std::runtime_error(error);
            const auto* state = renderer.sceneState();
            check(state && state->pickables.size() == 2, "Both mesh keys must survive frame changes");
            const auto& passes = graph.passes();
            const auto it = std::find_if(passes.begin(), passes.end(), [](const auto& pass) {
                return pass.name == "character-skinning";
            });
            check(it != passes.end(), "Missing skinning pass");
            rhi::NullCommandRecorder recorder;
            it->recordCommands(recorder);
            if (serial < 2) check(std::any_of(recorder.calls.begin(), recorder.calls.end(),
                [](const auto& call) { return call.name == "dispatch"; }), "Missing per-slot skinning");
            renderer.onFrameSubmitted(++serial);
        }
        renderer.onUnload(context);
        retired();
    }
}
} // namespace

int main(int argc, char** argv) try {
    check(argc == 3, "Expected a shader directory and project root");
    staticDepthStream();
    lightmapTransfer();
    ownership();
    staged(std::filesystem::u8path(argv[2]), argv[1]);
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
