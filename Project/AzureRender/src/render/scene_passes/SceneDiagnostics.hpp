#pragma once
#include "assets/GltfLoader.hpp"
#include "render/ViewFogBinding.hpp"
#include "render/IrradianceQuery.hpp"
#include "render/ScreenSpaceReflection.hpp"
#include "scene/SceneTransformCache.hpp"
#include "scene/RenderBatching.hpp"
#include <array>
#include <cstdint>
#include <iosfwd>
#include <map>
#include <string>
#include <vector>

namespace azurerender {
class SceneMaterialTable;
class SceneMaterialSampling;
class SceneOcclusionPass;
class SceneMotionPass;
class SceneRadianceSelection;
class SurfaceRadianceCache;
class ShadowHistoryCache;
class SceneMultisampling;
class OutlineProjectionResources;
class ImmutableBytePool;
struct SceneInstanceSnapshot;

// All views are borrowed for the duration of the formatting call.
class SceneDiagnostics final {
  public:
    struct Playback {
        const LoadedAsset& asset;
        std::size_t index;
        float time;
        bool playing;
    };
    struct Mesh {
        const LoadedAsset& asset;
        std::size_t globalMaterialBase;
    };
    struct Geometry {
        const LoadedAsset& primary;
        const std::vector<Mesh>& additional;
        const std::vector<scene::SceneInstance>& instances;
        const SceneInstanceSnapshot* snapshot;
    };
    struct LoadTimings {
        double cpuPrepareMs = 0, meshUploadMs = 0, materialUploadMs = 0, sharedTexturesMs = 0;
        double buffersMs = 0, skinningMs = 0, descriptorsMs = 0, pipelinesMs = 0;
    };
    struct Lighting {
        const SurfaceRadianceCache* surface;
        const SceneRadianceSelection& selection;
        unsigned sampleSpacing;
        bool singlePrepared, singleActive, opaquePrepared, opaqueActive;
        std::uint64_t opaqueBytes;
        const ShadowHistoryCache* history;
        std::uint64_t requests, eligible, hits;
    };
    struct GeometryStats {
        std::size_t identities;
        scene::SceneTransformCache::Statistics transforms;
        std::size_t poses, copies, shared, dispatches;
        std::uint64_t vertices, outputBytes, reusedInstances, reusedVertices;
        unsigned tilesPerGroup;
        bool sortPrepared;
        std::uint64_t sortBytes, sortVertices;
        const std::string& sortFallback;
        unsigned joints, vertexCapacity;
    };
    struct Reflection {
        bool snapshot, prepared, active, shading, projected;
        ScreenSpaceReflectionAlgorithm requested;
        const char* producer;
        std::string fallback;
        bool temporal, historyValid;
        const std::string& historyPreparation;
        std::uint64_t submission, input;
        std::array<float, 2> offset;
        bool ownsMotion;
        std::uint64_t reprojectionBytes;
        const std::string& preparation;
        unsigned levels, width, height;
        std::uint64_t imageBytes;
    };
    struct Frame {
        std::size_t slot;
        const SceneOcclusionPass& occlusion;
        const SceneMotionPass& motion;
        bool temporalSamples;
        const SceneMaterialSampling& sampling;
        unsigned isolationMode;
        const IrradianceQueryParameters& query;
        bool clipmap, gridVariants, grid;
    };
    struct Raster {
        const SceneMultisampling* multisampling;
        unsigned samples;
        const OutlineProjectionResources* outline;
        float shadowDistance;
        std::array<float, 4> cascadeSplits;
        std::size_t uniformBytes;
        std::map<std::string, std::size_t> uniformBlockBytes;
        bool referencePrepared, referenceEnabled, retain;
        const ViewFogBinding& fog;
        bool fogEnabled;
        FogViewMatch fogMatch;
        bool objectShadow, exactBias;
        std::uint64_t atlasDepthBytes;
        bool platform;
    };
    struct Materials {
        const SceneMaterialTable& table;
        const ImmutableBytePool* pool;
        const LoadTimings& timings;
        std::uint64_t decodedBytes;
        unsigned layoutVersion;
    };
    static void appendHudText(std::ostringstream&, Playback);
    static void appendCaptureManifestFields(std::ostream&, const Geometry&, const Lighting&,
                                            const GeometryStats&, const Frame&, const Reflection&,
                                            const Raster&, const Materials&, std::size_t animationIndex);
    static std::uint64_t materialSourcePixelBytes(const LoadedAsset&);
};
} // namespace azurerender
