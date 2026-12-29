#pragma once
#include <iosfwd>

namespace azurerender::mesh {
struct MeshResources;
struct MeshFeatureSet;
class MeshAssetLoader;

void appendMeshCapture(std::ostream&, const MeshResources&, const MeshFeatureSet&, const MeshAssetLoader&);
} // namespace azurerender::mesh
