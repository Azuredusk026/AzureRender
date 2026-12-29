#include "assets/GltfLoader.hpp"
#include "render/features/strands/StrandGroom.hpp"
#include "runtime/ComponentRegistry.hpp"
#include "scene/RenderComponentSet.hpp"

#include <cmath>
#include <cstring>
#include <iostream>
#include <stdexcept>

namespace {
using namespace azurerender;
using namespace strands;
using Settings = scene::MeshStrands;

void check(bool ok, const char* what) { if (!ok) throw std::runtime_error(what); }
template<class F> void rejects(F&& f) {
    try { f(); } catch (const std::invalid_argument&) { return; }
    throw std::runtime_error("Accepted invalid strand data");
}

void registryContract() {
    auto registry = makeRuntimeComponentRegistry();
    const auto id = Settings::kTypeId;
    auto fields = registry.defaults(id);
    fields["data"]["wind"] = {1, -.6F, .4F};
    fields["data"]["capacity"] = 262144;
    ecs::World world;
    auto entity = world.createEntity();
    registry.install(id, world, entity, fields);
    auto saved = registry.encode(id, world, entity);
    auto data = registry.projectRenderComponents({{id, Json::parse(saved.dump())}});
    const auto* settings = data->get<Settings>();
    check(settings && settings->capacity == 262144 && settings->wind[1] == -.6F, "Strand round trip");
    const Json invalidValues = {{"length", -1}, {"segments", 9}, {"capacity", 524289},
                                {"guides", 0}, {"brush", {0, 1, 2}}};
    for (const auto& [key, bad] : invalidValues.items()) {
        auto invalid = fields;
        invalid["data"][key] = bad;
        bool rejected = false;
        try { registry.validate(id, invalid); }
        catch (const std::out_of_range&) { rejected = true; }
        check(rejected, "Accepted property outside declared range");
    }
    fields["version"] = 2;
    rejects([&] { registry.validate(id, fields); });
}

void distribution() {
    LoadedAsset mesh;
    mesh.vertices.resize(6);
    mesh.vertices[1].position[0] = 1;
    mesh.vertices[2].position[2] = 1;
    mesh.vertices[3].position[0] = 2;
    mesh.vertices[4].position[0] = 5;
    mesh.vertices[5].position = {2, 0, 1};
    mesh.indices = {0, 2, 1, 3, 5, 4, 0, 0, 1};
    Settings s;
    s.capacity = 4096;
    s.guides = 32;
    auto groom = buildGroom(mesh, s);
    check(groom.roots.size() == s.capacity && groom.anchors.size() == s.guides && groom.area == 2., "Groom size");
    unsigned left = 0;
    for (const auto& r : groom.roots) {
        const auto& p = r.positionLength;
        if (p[0] <= 1) { ++left; check(p[0] + p[2] <= 1.00001F, "Left triangle"); }
        else check(p[0] >= 2 && (p[0] - 2) / 3 + p[2] <= 1.00001F, "Right triangle");
        check((r.guides & 65535U) < s.guides && (r.guides >> 16) < s.guides && p[3] > 0, "Guide indices");
    }
    check(left >= 1018 && left <= 1030, "Growth should be proportional to area");
    s.capacity /= 2;
    const auto half = buildGroom(mesh, s);
    check(std::memcmp(groom.roots.data(), half.roots.data(), s.capacity * sizeof(Root)) == 0, "Density prefix changed");
    s.groomMap = true;
    rejects([&] { (void)buildGroom(mesh, s); });
    mesh.vertexColors.assign(6, {1, .2F, .01F, 0});
    mesh.texcoord1.assign(6, {.5F, 1.F});
    rejects([&] { (void)buildGroom(mesh, s); });
    for (unsigned i = 0; i < 3; ++i) mesh.vertexColors[i][3] = .5F;
    s.guides = 1;
    const auto masked = buildGroom(mesh, s);
    for (const auto& r : masked.roots)
        check(r.positionLength[0] <= 1 && r.guides == 0 && (r.pigment & 255U) == 255, "Masked growth");
    mesh.indices[0] = 7;
    rejects([&] { (void)buildGroom(mesh, s); });
    mesh.indices[0] = 2;
    mesh.jointNodes.push_back(0);
    rejects([&] { (void)buildGroom(mesh, s); });
}

void verifyModel(const char* path) {
    auto mesh = loadGltfAsset(path);
    Settings s;
    s.groomMap = true;
    auto groom = buildGroom(mesh, s);
    check(groom.area > .01, "Empty model");
    std::cout << path << " triangles=" << mesh.indices.size() / 3 << " growth=" << groom.area << '\n';
}
} // namespace

int main(int argc, char** argv) {
    try {
        registryContract();
        distribution();
        for (int i = 1; i < argc; ++i) verifyModel(argv[i]);
        std::cout << "Strand groom checks passed\n";
    } catch (const std::exception& e) { std::cerr << e.what() << '\n'; return 1; }
}
