#pragma once
#include "scenes/mesh/MeshResources.hpp"
#include "render/SceneInstanceSnapshot.hpp"

namespace azurerender::mesh {
struct MeshFeatureSet;
struct CameraBasis;

class MeshFrameBuilder final {
public:
    MeshFrameBuilder(MeshResources& data, MeshFeatureSet& features, bool localLighting)
        : data_(data), features_(features), localLighting_(localLighting) {}
    void prepare(const SceneFrameData&);
    void buildSceneState();

private:
    void begin(const SceneFrameData&);
    void publishInstanceSnapshot(SceneOcclusionPass::Output, const SceneFrameData& frame);
    void prepareLocalTransport(const SceneFrameData&);

    MeshResources& data_;
    MeshFeatureSet& features_;
    const bool localLighting_;
    const GridVariant* updateIrradianceVariant(std::size_t frame);
    void buildUniformValues(const SceneFrameData&);
    void buildSky(const SceneFrameData&, const CameraBasis&);
    void buildView(const SceneFrameData&, const internal::Vector3& forward);
    void updateClusteredLighting(const internal::Matrix4& view, const internal::Matrix4& projection);
    RecordingBufferSet prepareRecordingBuffers(SceneOcclusionPass::Output);
};
} // namespace azurerender::mesh
