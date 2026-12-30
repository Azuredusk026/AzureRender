#include "app/AzureRenderInternal.hpp"
#include "render/ScenePicking.hpp"

#include <cassert>
#include <cmath>
#include <cstdio>

namespace {

using azurerender::internal::pickRayDirection;
using azurerender::internal::rayTriangleDistance;
using azurerender::internal::Vector3;

constexpr float kEpsilon = 1.0e-4F;

bool nearEqual(const float left, const float right) {
    return std::abs(left - right) < kEpsilon;
}

bool checkSceneHits() {
    using namespace azurerender;
    RendererSceneState scene;
    const CameraPickRay ray{{0, 0, 0}, {0, 0, 1}};
    if (closestPrimitive(scene, ray) || closestPickable(scene, ray)) return false;
    internal::Matrix4 identity{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    LoadedAsset mesh;
    for (float depth : {6.F, 4.F}) {
        for (const auto& v : {Vector3{-1, -1, depth}, Vector3{1, -1, depth}, Vector3{0, 1, depth}}) {
            AssetVertex vertex{};
            vertex.position = v;
            vertex.morph0 = {2, 0, 0};
            mesh.vertices.push_back(vertex);
        }
    }
    mesh.indices = {0, 1, 2, 3, 4, 5, 0, 1, 99, 0};
    mesh.primitives.resize(5);
    mesh.primitives[0].firstIndex = UINT32_MAX;
    mesh.primitives[0].indexCount = 3;
    mesh.primitives[1].indexCount = 3;
    mesh.primitives[2].firstIndex = 3;
    mesh.primitives[2].indexCount = 3;
    mesh.primitives[3] = mesh.primitives[2];
    mesh.primitives[4].firstIndex = 6;
    mesh.primitives[4].indexCount = 4;
    scene.asset = &mesh;
    scene.modelMatrix = identity.data();
    auto primitive = closestPrimitive(scene, ray);
    if (!primitive || primitive->index != 2 || !nearEqual(primitive->distance, 4)) return false;
    if (closestPrimitive(scene, {{0, 0, 0}, {0, 0, -1}})) return false;

    // A morph offsets the triangle. Its joint moves it back onto the
    // ray before instance translation. Both transforms affect the answer.
    AssetPose pose;
    pose.jointMatrices.push_back(identity);
    pose.jointMatrices.front()[12] = -2;
    pose.jointMatrices.front()[14] = -1;
    auto model = identity;
    model[14] = -1;
    scene.pickables.push_back({});
    scene.pickables.push_back({"rest", &mesh, identity, nullptr, {}});
    scene.pickables.push_back({"posed", &mesh, model, &pose, {1, 0}});
    auto node = closestPickable(scene, ray);
    if (!node || node->index != 2 || !nearEqual(node->distance, 2)) return false;
    scene.pickables.back().pose = nullptr;
    node = closestPickable(scene, ray);
    return node && node->index == 1 && nearEqual(node->distance, 4);
}

}  // namespace

int main() {
    if (!checkSceneHits()) {
        std::fprintf(stderr, "Static or deformed scene picking failed\n");
        return 1;
    }
    // Ray at the origin pointing +Z. Triangle lying in the XY plane at z=5.
    const Vector3 origin = {0.0F, 0.0F, 0.0F};
    const Vector3 direction = {0.0F, 0.0F, 1.0F};
    const Vector3 v0 = {-1.0F, -1.0F, 5.0F};
    const Vector3 v1 = {1.0F, -1.0F, 5.0F};
    const Vector3 v2 = {0.0F, 1.0F, 5.0F};

    // Direct hit through the centroid.
    const float hit = rayTriangleDistance(origin, direction, v0, v1, v2);
    assert(hit > 0.0F);
    assert(nearEqual(hit, 5.0F));

    // Ray offset to the side must miss.
    const Vector3 missOrigin = {2.0F, 2.0F, 0.0F};
    assert(rayTriangleDistance(missOrigin, direction, v0, v1, v2) < 0.0F);

    // Ray pointing away must miss.
    const Vector3 awayDirection = {0.0F, 0.0F, -1.0F};
    assert(rayTriangleDistance(origin, awayDirection, v0, v1, v2) < 0.0F);

    // Degenerate triangle (zero area) must miss, not crash.
    const Vector3 degenerate0 = {1.0F, 1.0F, 5.0F};
    const Vector3 degenerate1 = {1.0F, 1.0F, 5.0F};
    const Vector3 degenerate2 = {2.0F, 1.0F, 5.0F};
    assert(rayTriangleDistance(
        origin, direction, degenerate0, degenerate1, degenerate2) < 0.0F);

    // pickRayDirection: center of viewport looks straight ahead (+Z).
    const Vector3 camera = {0.0F, 0.0F, 0.0F};
    const Vector3 target = {0.0F, 0.0F, 1.0F};
    const Vector3 centerDirection = pickRayDirection(camera, target, 0.5F, 0.5F, 1.0F);
    assert(nearEqual(centerDirection[0], 0.0F));
    assert(nearEqual(centerDirection[1], 0.0F));
    assert(centerDirection[2] > 0.9F);

    // Corner of viewport deviates from the forward axis.
    const Vector3 cornerDirection = pickRayDirection(camera, target, 0.0F, 0.0F, 1.0F);
    assert(cornerDirection[0] > 0.0F);
    assert(cornerDirection[1] > 0.0F);

    // Wide aspect bends the horizontal axis further than vertical.
    const Vector3 wideDirection = pickRayDirection(camera, target, 0.0F, 0.5F, 2.0F);
    const Vector3 narrowDirection = pickRayDirection(camera, target, 0.0F, 0.5F, 1.0F);
    assert(std::abs(wideDirection[0]) > std::abs(narrowDirection[0]));

    // End-to-end: ray through a triangle positioned along the camera forward.
    const Vector3 tri0 = {0.0F, 1.0F, 4.0F};
    const Vector3 tri1 = {-1.0F, -1.0F, 4.0F};
    const Vector3 tri2 = {1.0F, -1.0F, 4.0F};
    const float centerHit = rayTriangleDistance(
        camera, centerDirection, tri0, tri1, tri2);
    assert(centerHit > 0.0F);
    assert(nearEqual(centerHit, 4.0F));

    // The authored character lens uses a 1.6 focal scale. Picking must hit
    // the same world point as its positive-height Vulkan screen projection.
    const Vector3 eye{0,0,3}, aim{0,0,0}, point{.4F,.2F,0};
    auto lens=azurerender::internal::perspective(3.14159265358979323846F/3,16.0F/9,.1F,100);
    lens[0]*=1.6F;lens[5]*=1.6F;
    const auto vp=azurerender::internal::multiply(lens,azurerender::internal::lookAt(eye,aim,{0,1,0}));
    const float w=vp[3]*point[0]+vp[7]*point[1]+vp[11]*point[2]+vp[15];
    const float u=.5F+.5F*(vp[0]*point[0]+vp[4]*point[1]+vp[8]*point[2]+vp[12])/w;
    const float v=.5F+.5F*(vp[1]*point[0]+vp[5]*point[1]+vp[9]*point[2]+vp[13])/w;
    const auto actual=pickRayDirection(eye,aim,u,v,16.0F/9);
    const auto expected=azurerender::internal::normalize(azurerender::internal::subtract(point,eye));
    if (azurerender::internal::dot(actual,expected)<=.99999F) {
        std::fprintf(stderr,"Picking ray differs from the rendered character lens\n");
        return 1;
    }

    return 0;
}
