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
// All positions are expressed in the same world-space metre coordinate system.
nlohmann::json measureSurfaceCoverage(const std::vector<SurfaceMesh>& candidates,
    const std::vector<SurfaceMesh>& references,double planeTolerance,std::size_t workLimit,bool includePeers);
}
