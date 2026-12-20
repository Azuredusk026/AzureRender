#pragma once
#include "extensions/IExecutableRenderFeature.hpp"
#include "render/RenderGraph.hpp"
#include "render/SceneInstanceSnapshot.hpp"
#include <memory>
#include <optional>

namespace azurerender {
class CharacterSceneRenderer;
using CharacterResource = RenderGraph::ResourceId;

struct CharacterGeometryBindings {
    std::shared_ptr<const RenderContext> context;
    std::shared_ptr<const SceneInstanceSnapshot> instances;
    std::vector<CharacterResource> vertices, indices;
    CharacterResource joints, instanceData, morphTargets, morphWeights;
    std::optional<CharacterResource> skinned;
    void use(RenderGraph &, RenderGraph::PassId, bool instanceDataNeeded) const;
};
struct CharacterShadowOutputs {
    std::optional<CharacterResource> bounds, objectRecords, objectAtlas;
    RenderGraph::PassId shadowReady;
};
struct CharacterFogOutputs {
    std::optional<CharacterResource> parameters, volume;
};
struct CharacterReflectionInputs {
    CharacterResource depthAttachment, sampledDepth, color;
    std::optional<CharacterResource> transparentIndices;
};

inline constexpr RenderGraphKey<CharacterGeometryBindings> characterGeometry{"character.geometry"};
inline constexpr RenderGraphKey<CharacterShadowOutputs> characterShadow{"character.shadow"};
inline constexpr RenderGraphKey<CharacterFogOutputs> characterFog{"character.fog"};
inline constexpr RenderGraphKey<std::optional<CharacterResource>> characterOutline{"character.outline-mask"};
inline constexpr RenderGraphKey<CharacterReflectionInputs> characterReflectionInputs{
    "character.reflection-inputs"};
inline constexpr RenderGraphKey<std::optional<CharacterResource>> characterReflection{
    "character.filtered-reflection"};

// The renderer owns the per-view allocations and retires them with its submission fences.
// These features declare passes over prepared geometry without allocating a second GPU copy.
class CharacterGraphFeature : public IExecutableRenderFeature {
  public:
    explicit CharacterGraphFeature(CharacterSceneRenderer &renderer) : renderer_(renderer) {}
    void attach(const RenderContext &) override {}
    void prepare(const SceneFrameData &) override {}
    void detach(const RenderContext &) noexcept override {}

  protected:
    CharacterSceneRenderer &renderer_;
};

class CharacterShadowFeature final : public CharacterGraphFeature {
  public:
    using CharacterGraphFeature::CharacterGraphFeature;
    std::string_view name() const noexcept override { return "character.shadow"; }
    RenderFeatureStage stage() const noexcept override { return RenderFeatureStage::Shadow; }
    void declarePasses(RenderGraph &, const SceneGraphResources &, const RenderContext &,
                       RenderGraphBlackboard &) override;
};

class CharacterOutlineFeature final : public CharacterGraphFeature {
  public:
    using CharacterGraphFeature::CharacterGraphFeature;
    std::string_view name() const noexcept override { return "character.outline"; }
    RenderFeatureStage stage() const noexcept override { return RenderFeatureStage::OpaqueScene; }
    void declarePasses(RenderGraph &, const SceneGraphResources &, const RenderContext &,
                       RenderGraphBlackboard &) override;
};

class CharacterReflectionFeature final : public CharacterGraphFeature {
  public:
    using CharacterGraphFeature::CharacterGraphFeature;
    std::string_view name() const noexcept override { return "character.reflection"; }
    RenderFeatureStage stage() const noexcept override { return RenderFeatureStage::OpaqueScene; }
    void declarePasses(RenderGraph &, const SceneGraphResources &, const RenderContext &,
                       RenderGraphBlackboard &) override;
};
} // namespace azurerender
