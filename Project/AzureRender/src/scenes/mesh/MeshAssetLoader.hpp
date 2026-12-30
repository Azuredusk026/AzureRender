#pragma once
#include "scenes/mesh/MeshResources.hpp"
#include "render/scene_passes/SceneDiagnostics.hpp"
#include "assets/TextureMipChain.hpp"
#include <deque>
#include <functional>
#include <future>

namespace azurerender {
struct SceneMaterialCache;
namespace mesh {
struct MeshFeatureSet;
class MeshFrameBuilder;
class MeshPrograms;

// Scoped upload jobs own their timing and background pipeline build. Joining
// before detaching the targets protects cancellation during a deferred load.
class MeshAssetLoader final {
public:
    MeshAssetLoader(MeshResources& data, MeshFeatureSet& features, MeshPrograms& programs, MeshFrameBuilder& frame)
        : data_(data), features_(features), programs_(programs), frame_(frame) {}
    ~MeshAssetLoader() { cancel(); }
    bool prepare(const RenderContext&, double budgetMs);
    bool reuse(const RenderContext&);
    bool acceptsStudioLight(const SkySettings&) const;
    void replaceStudioLight(const SkySettings&, const EnvironmentImage&);
    void cancel() noexcept;
    void releaseAssets();
    const SceneDiagnostics::LoadTimings& timings() const noexcept { return loadTimings_; }
    std::uint64_t decodedBytes() const noexcept { return decodedMaterialPixelBytes_; }

private:
    MeshResources& data_;
    MeshFeatureSet& features_;
    MeshPrograms& programs_;
    MeshFrameBuilder& frame_;
    void initializeLoad(const RenderContext& context, bool blocking);
    void bindLoadContext(const RenderContext&);
    void preparePreview(LoadedAsset& primary, const std::string& resolvedAssetPath);
    std::size_t prepareMeshes(const RenderContext&, const scene::ResourceLayout&, SceneMaterialCache&,
                              bool blocking);
    void queueMeshUpload(std::size_t key);
    void configureMaterialAccess(const RenderContext&);
    void queueViewResources(const RenderContext&);
    void enqueueLoad(std::string label, double& elapsed, std::function<void()> action, bool alwaysReport = false);
    std::deque<std::function<void()>> loadJobs_;
    std::optional<RenderContext> pending_;
    std::future<void> graphicsPreparation_;
    bool finishPreparedGraphics();
    enum class State { Fresh, Loading, Ready, Failed };
    State state_ = State::Fresh;
    SceneDiagnostics::LoadTimings loadTimings_;
    std::uint64_t decodedMaterialPixelBytes_ = 0;

    void createTexture();
    void createEnvironmentPrefilter(const GpuTexture&, const WorldRadiance*);
    void createEnvironment();
    void uploadEnvironment(const EnvironmentImage&, GpuTexture&, const WorldRadiance*);
    template <typename Pixels>
    void uploadTextureData(const Pixels& pixels, std::uint32_t width, std::uint32_t height, VkFormat format,
                           bool clampVertical, GpuTexture& texture, std::uint32_t mipLevels = 1,
                           TextureFilterSemantic semantic = TextureFilterSemantic::Linear, float alphaCutoff = 0,
                           const TextureImportSettings* importSettings = nullptr);
};
} // namespace mesh
} // namespace azurerender
