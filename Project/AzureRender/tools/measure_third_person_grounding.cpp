#include "animation/FootSole.hpp"
#include "animation/PresentedPose.hpp"
#include <fstream>
#include <iomanip>
#include <iostream>
#include <stdexcept>

using nlohmann::json;

const json& hero(const json& observations) {
    for (const auto& observation : observations) {
        if (observation.at("node") == "hero") return observation;
    }
    throw std::runtime_error("Missing hero observation");
}

int main(int argc, char** argv) try {
    using namespace azurerender;
    if (argc != 4) throw std::runtime_error("usage: grounding_probe model profile runtime-report");
    const auto mesh = loadGltfAsset(argv[1]);
    const auto bind = bindAnimationPose(mesh);
    const PreparedAssetAnimations samples(mesh);
    json profile, report;
    std::ifstream(argv[2]) >> profile;
    std::ifstream(argv[3]) >> report;
    const auto& feet = profile.at("footPlant");
    const auto& footprint = feet.at("soleFootprint");
    std::array<std::vector<std::size_t>,2> vertices;
    const auto index = [&mesh](const std::string& name) {
        const auto node = std::find_if(mesh.nodes.begin(), mesh.nodes.end(),
            [&name](const auto& item) { return item.name == name; });
        if (node == mesh.nodes.end()) throw std::runtime_error("Missing foot joint " + name);
        return static_cast<std::size_t>(node-mesh.nodes.begin());
    };
    for (std::size_t side = 0; side < vertices.size(); ++side) {
        const auto& leg = feet.at("legs").at(side);
        std::optional<std::size_t> toe;
        if (leg.contains("toe")) toe = index(leg.at("toe"));
        vertices[side] = bindFootSole(mesh, bind, index(leg.at("joints").at(2)), toe,
            footprint.at("minimumWeight"), footprint.at("bindBand")).shoe;
        if (vertices[side].empty()) throw std::runtime_error("Missing shoe geometry");
    }

    std::cout << std::setprecision(9) << "frame,side,vertex,x,y,z\n";
    for (const auto& observed : report.at("routeFrames")) {
        const auto& animation = hero(observed.at("animations"));
        const auto& footPlant = animation.at("footPlant");
        NodeAnimationFrame frame;
        frame.clip = animation.at("clip");
        frame.time = animation.at("time");
        frame.morph = animation.at("morph");
        for (const auto& sample : animation.at("samples")) {
            frame.samples.push_back({sample.at("clip"), sample.at("time"), sample.at("weight"),
                                     sample.at("loop"), sample.at("duration")});
        }
        auto pose = samplePresentedAnimationPose(mesh, frame, &samples);
        for (const auto& bone : footPlant.at("bones")) {
            pose.local.at(bone.at("index")).rotation = bone.at("rotation");
        }
        resolveAssetPose(mesh, pose);
        const auto model = footPlant.at("model").get<internal::Matrix4>();
        for (std::size_t side = 0; side < vertices.size(); ++side) {
            for (const auto vertex : vertices[side]) {
                const auto world = internal::transformPosition(model,
                    deformedVertexPosition(mesh, vertex, &pose, frame.morph));
                std::cout << observed.at("frame") << ',' << side << ',' << vertex;
                for (const auto component : world) std::cout << ',' << component;
                std::cout << '\n';
            }
        }
    }
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
