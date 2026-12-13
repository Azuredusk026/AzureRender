#include "foot_grounding/FootSole.hpp"
#include "animation/PresentedPose.hpp"
#include "runtime/LevelSession.hpp"
#include "runtime/PhysicsWorld.hpp"
#include "runtime/physics/PhysicsShapeFactory.hpp"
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

struct ReplayPhysics {
    using Vector = azurerender::internal::Vector3;
    azurerender::RuntimeLifecycle runtime;
    std::unique_ptr<azurerender::LevelSession> levels;
    azurerender::PhysicsWorld world;
    azurerender::ecs::Entity actor=azurerender::ecs::kInvalidEntity;
    azurerender::game::Character shape;
    float cameraRadius=0;

    ReplayPhysics(const std::filesystem::path& project, const std::string& node) {
        using namespace azurerender;
        runtime.start();
        levels=std::make_unique<LevelSession>(Project::load(project),runtime);
        actor=runtime.entity(node);
        const auto* settings=runtime.world().tryGet<game::Character>(actor);
        if (!settings) throw std::runtime_error("Replay actor has no character capsule");
        shape=*settings;
        std::string selected;
        runtime.world().each<game::ThirdPersonCamera>([&](auto entity,const auto& camera) {
            const auto name=runtime.nodeId(entity);
            if (camera.target==node && (selected.empty() || name<selected)) {
                selected=name;
                cameraRadius=camera.collisionRadius;
            }
        });
        if (!(cameraRadius>0)) throw std::runtime_error("Replay actor has no follow camera");
        world.setMeshResolver(collisionMeshAssets(levels->assets()));
        world.validateScene(runtime);
        world.step(runtime,1.F/60.F,{});
    }

    float base(const Vector& actorPosition) const {
        return actorPosition[1]+shape.centerOffset-shape.halfHeight-shape.radius;
    }

    std::optional<float> floor(const Vector& point,float capsuleBase,float reach) const {
        constexpr float radiansPerDegree=.01745329252F;
        return world.staticFloorHeight({point[0],capsuleBase-reach,point[2]},capsuleBase+reach,
                                       std::cos(shape.maximumSlope*radiansPerDegree));
    }

    bool clear(const Vector& from,const Vector& lens) const {
        using namespace azurerender;
        const auto chord=internal::subtract(lens,from);
        const auto hit=world.sphereSweep(from,chord,cameraRadius,actor,SweepTriangleFaces::Both);
        return !hit || hit->fraction>=.9999F;
    }

    float eyeToAxis(const Vector& eye,const Vector& position) const {
        const float center=position[1]+shape.centerOffset;
        const float closestY=std::clamp(eye[1],center-shape.halfHeight,center+shape.halfHeight);
        return std::hypot(eye[0]-position[0],eye[1]-closestY,eye[2]-position[2]);
    }
};

int main(int argc, char** argv) try {
    using namespace azurerender;
    const bool native=argc==6 && std::string_view(argv[4])=="--project";
    if (argc != 4 && !native)
        throw std::runtime_error("usage: grounding_probe model profile runtime-report [--project project]");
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

    std::unique_ptr<ReplayPhysics> physics;
    std::optional<ReplayPhysics::Vector> lastEye;
    json readback=json::array();
    if (native)
        physics=std::make_unique<ReplayPhysics>(std::filesystem::u8path(argv[5]),"hero");
    else
        std::cout << std::setprecision(9) << "frame,side,vertex,x,y,z\n";
    for (const auto& observed : report.at("routeFrames")) {
        json record;
        float capsuleBase=0.F;
        if (physics) {
            const auto& actor=hero(observed.at("characters"));
            const auto position=actor.at("position").get<ReplayPhysics::Vector>();
            const auto lens=observed.at("camera").get<ReplayPhysics::Vector>();
            const auto target=observed.at("target").get<ReplayPhysics::Vector>();
            capsuleBase=physics->base(position);
            const auto floor=physics->floor(position,capsuleBase,physics->shape.stepHeight+physics->shape.radius);
            record={{"frame",observed.at("frame")},{"floorY",floor ? json(*floor) : json(nullptr)},
                    {"cameraPathClear",!lastEye || physics->clear(*lastEye,lens)},
                    {"sightClear",physics->clear(target,lens)},
                    {"eyeToCapsuleAxisM",physics->eyeToAxis(lens,position)}};
            lastEye=lens;
            if (!observed.value("measureSoles",false)) {
                readback.push_back(std::move(record));
                continue;
            }
            record["soles"]=json::array();
        }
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
            auto& joint=pose.local.at(bone.at("index"));
            joint.rotation=bone.at("rotation");
            if (const auto t=bone.find("translation"); t!=bone.end()) joint.translation=*t;
        }
        resolveAssetPose(mesh, pose);
        const auto model = footPlant.at("model").get<internal::Matrix4>();
        for (std::size_t side = 0; side < vertices.size(); ++side) {
            float lowest=std::numeric_limits<float>::infinity();
            std::size_t covered=0;
            for (const auto vertex : vertices[side]) {
                const auto world = internal::transformPosition(model,
                    deformedVertexPosition(mesh, vertex, &pose, frame.morph));
                if (physics) {
                    if (const auto floor=physics->floor(world,capsuleBase,.16F)) {
                        lowest=std::min(lowest,world[1]-*floor);
                        ++covered;
                    }
                } else {
                    std::cout << observed.at("frame") << ',' << side << ',' << vertex;
                    for (const auto component : world) std::cout << ',' << component;
                    std::cout << '\n';
                }
            }
            if (physics) {
                record["soles"].push_back({{"side",side},{"vertices",vertices[side].size()},
                    {"measured",covered},{"minimumNetM",covered ? json(lowest) : json(nullptr)}});
            }
        }
        if (physics) readback.push_back(std::move(record));
    }
    if (physics) {
        std::cout << json{{"cameraRadiusM",physics->cameraRadius},{"characterRadiusM",physics->shape.radius},
                          {"frames",std::move(readback)}}.dump() << '\n';
    }
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
