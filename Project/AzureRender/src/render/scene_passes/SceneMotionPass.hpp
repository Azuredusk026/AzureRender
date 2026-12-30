#pragma once
#include "render/MotionVectorPass.hpp"
#include "render/TemporalViewState.hpp"
#include "render/MorphGpuData.hpp"
#include "render/scene_passes/SceneMaterialFrame.hpp"
namespace azurerender {
class SceneMaterialTable;
class SceneMeshStore;
class OutlineProjectionResources;
struct SceneInstanceSnapshot;
class SceneMotionPass final {
  public:
    struct Setup {
        MotionVectorTarget* output;
        MotionVectorTarget* reflection;
        const std::string& shaders;
        std::size_t materials;
        unsigned slots;
        bool ellipse, culling, depth;
    };
    struct View {
        unsigned width, height;
        std::uint64_t generation, cut;
        const MotionMatrix& projection;
        const MotionMatrix& view;
        float exposure;
        bool temporal;
    };
    struct Sampling {
        MotionMatrix projection;
        std::array<float, 2> jitter;
    };
    struct Pose {
        const AssetPose& pose;
        std::array<float, 2> morph;
    };
    // Synchronous lookups borrow lvalue callables only for the duration of prepare.
    template <class T> class Lookup {
        const void* context_;
        T (*read_)(const void*, std::size_t);

      public:
        template <class F>
        explicit Lookup(F& fn)
            : context_(&fn), read_([](const void* p, std::size_t index) -> T {
                  return (*static_cast<const F*>(p))(index);
              }) {}
        T operator()(std::size_t key) const { return read_(context_, key); }
    };
    struct Geometry {
        const SceneInstanceSnapshot& snapshot;
        const SceneMeshStore& meshes;
        const SceneMaterialTable& materials;
        const std::vector<std::shared_ptr<const AssetPose>>& bindPoses;
        const std::vector<MorphGpuMesh>& morph;
        Lookup<const LoadedAsset&> mesh;
        Lookup<Pose> pose;
    };
    struct Bindings {
        unsigned slot;
        const rhi::GpuBuffer &instances, &joints, &weights, &targets;
        const OutlineProjectionResources* outline;
        SampledTextureBinding coverage;
        std::array<float, 3> camera;
        const SceneMaterialFrame& materialFrame;
    };
    SceneMotionPass() = default;
    SceneMotionPass(const SceneMotionPass&) = delete;
    SceneMotionPass& operator=(const SceneMotionPass&) = delete;
    ~SceneMotionPass() { releaseTarget(); }
    void initialize(rhi::IRhi&, rhi::IGpuAllocator&, const Setup&);
    void releaseTarget() noexcept;
    void clearHistory(const TemporalPreparedFrame*& published) noexcept;
    Sampling prepareView(const View&, const TemporalPreparedFrame*& published);
    void prepare(const Geometry&, const Bindings&);
    bool submit(std::uint64_t, const TemporalPreparedFrame*& published) noexcept;
    void abandon(const TemporalPreparedFrame*& published) noexcept;
    bool enabled() const noexcept { return gpu_ != nullptr; }
    const TemporalViewState& view() const noexcept { return temporal_; }
    const MotionVectorTarget* target() const noexcept { return target_; }
    MotionVectorPass& encoder() const;
    std::uint32_t previousValidObjects() const noexcept { return previousValid_; }
    const std::vector<MotionVectorDraw>& draws() const noexcept { return draws_; }
    const std::vector<MotionVectorDraw>& reflections() const noexcept { return reflections_; }

  private:
    void stage(const Geometry&, const Bindings&);
    TemporalViewState temporal_;
    MotionPoseHistory history_;
    std::vector<MotionPoseState> scratch_;
    MotionVectorTarget* target_ = nullptr;
    std::unique_ptr<MotionVectorPass> gpu_;
    std::vector<MotionVectorDraw> draws_, reflections_;
    std::array<float, 2> jitter_{};
    std::uint32_t previousValid_ = 0;
    bool reflectionOnly_ = false, busy_ = false;
};
} // namespace azurerender
