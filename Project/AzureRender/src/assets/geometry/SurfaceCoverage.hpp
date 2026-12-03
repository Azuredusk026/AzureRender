#pragma once
#include <array>
#include <string>
#include <vector>
#include <nlohmann/json.hpp>

namespace azurerender {
using SurfacePoint=std::array<double,3>;
using SurfaceTriangle=std::array<SurfacePoint,3>;
struct SurfaceMesh {
    std::string node,model;
    std::vector<SurfaceTriangle> faces;
};
struct ResidualFace {
    std::size_t source;
    SurfaceTriangle world,weights;
};
using ResidualBatch=std::vector<std::vector<ResidualFace>>;
std::string collisionProxyGltf(const std::vector<SurfaceTriangle>& local,const nlohmann::json& provenance);
// All positions are expressed in the same world-space metre coordinate system.
nlohmann::json measureSurfaceCoverage(const std::vector<SurfaceMesh>& candidates,
    const std::vector<SurfaceMesh>& references,double planeTolerance,std::size_t workLimit,bool includePeers,
    ResidualBatch* residual=nullptr);
}
