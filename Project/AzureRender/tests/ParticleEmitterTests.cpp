#include "animation/ParticlePose.hpp"
#include "runtime/ComponentRegistry.hpp"
#include "scene/RenderComponentSet.hpp"

using namespace azurerender;

int main() {
    using E = scene::ParticleEmitter;
    using namespace scene::particles;
    using Json = nlohmann::json;
    const auto require = [](bool condition, const char* message) {
        if (!condition) throw std::runtime_error(message);
    };
    const auto project = [](const Json& fields) {
        const auto components = runtimeComponentRegistry().projectRenderComponents(
            Json{{E::kTypeId, {{"type",E::kTypeId},{"version",1},{"data",fields}}}});
        return *components->get<E>();
    };
    const auto snow = project({{"rate",11.}, {"lifetime",26.}, {"prewarm",true}, {"extent",{5,10,0}},
        {"speedMin",.3}, {"speedMax",.3}, {"sizeMin",.02}, {"sizeMax",.04}});
    const auto invalid = [&](Json data) {
        bool rejected = false;
        try { (void)project(data); } catch (const std::exception&) { rejected = true; }
        require(rejected, "Invalid particle module was accepted");
    };
    invalid({{"lifetime",0}});
    invalid({{"sizeMin",2}});
    invalid({{"rate",0},{"count",4096},{"cycles",3}});
    invalid({{"rate",0},{"period",2},{"interval",1},{"cycles",3}});
    invalid({{"launches",0}});
    invalid({{"worldAcceleration","world"}});
    invalid({{"pulse",{1.1,1,1}}});
    invalid({{"clockNode",std::string(257,'x')}});
    invalid({{"upright",true},{"billboard",false}});
    invalid({{"alignDirection",true}});
    invalid({{"atlasFrames",0}});
    invalid({{"atlasFrames",3},{"rate",0},{"count",1400}});
    invalid({{"sourceSlots",2}});
    invalid({{"inheritSize",true}});
    invalid({{"birthSource","source"},{"prewarm",true}});
    invalid({{"birthSource","source"},{"rate",0}});
    const auto warm = project({{"rate",0.},{"lifetime",20.},{"delay",13.},{"period",24.},{"prewarm",true}});
    require(birth(warm,0.,0,1,2).value().age == 11. && !birth(warm,9.,0,1,2) &&
            birth(warm,13.,0,1,2).value().age == 0., "Warm burst must retain the previous cycle");
    for (unsigned tick = 0; tick <= 1800; ++tick) {
        const double now = double(tick) / 60.;
        const auto b = birth(snow, now, tick % 286U, 286, 2);
        require(b && b->age >= 0. && b->age < 26., "Prewarmed pool has a gap");
        const auto p = evaluate(snow, *b, {0,0,0,1});
        require(std::abs(p.translation[1] + .3F * float(b->age)) < .0001F && p.opacity == 1 &&
                p.scale[0] >= .02F && p.scale[0] <= .04F, "Continuous particle trajectory");
    }
    for (unsigned tier = 0; tier < 3; ++tier) {
        unsigned alive = 0;
        for (unsigned i = 0; i < 286; ++i) {
            const auto b = birth(snow,30.,i,286,tier);
            if (!b) continue;
            const auto high = birth(snow,30.,i,286,2);
            require(high && high->serial == b->serial && high->age == b->age, "Quality tier changed trajectory");
            ++alive;
        }
        require(alive == (tier == 0 ? 72U : tier == 1 ? 143U : 286U), "Unexpected particle count");
    }
    auto flower = project({{"rate",10.}, {"lifetime",10.}, {"speedMin",3.}, {"speedMax",3.},
        {"noise",.31}, {"frequency",.2}, {"spinWave",1.}, {"spinCycles",2.}, {"shrink",1.}});
    require(!birth(flower,1.99,20,100,2) && birth(flower,2.,20,100,2), "First birth time");
    const auto poseAt = [&](double t) { return evaluate(flower, birth(flower,t,0,100,2).value(), {0,0,0,1}); };
    const auto a = poseAt(2.);
    const auto b = poseAt(3.);
    require(a.translation == poseAt(2.).translation && a.rotation != b.rotation &&
            a.translation[0] != b.translation[0] && a.scale[0] > b.scale[0], "Particle seeking or modulation");
    const auto burst = project({{"rate",0.}, {"lifetime",3.5}, {"delay",2.}, {"period",60.},
        {"count",4}, {"cycles",2}, {"launches",2}, {"interval",1.}, {"direction",{0,0,0}},
        {"flight",2.}, {"launchVelocity",{0,45,0}}, {"launchAcceleration",{0,-19.62,0}},
        {"launchSpread",{2,0,0}}, {"pulse",{.2,-.3,.2}}, {"pulseHz",2.}, {"fadeOut",.25}});
    require(!birth(burst,1.99,0,16,2) && !birth(burst,2.,8,16,2) && birth(burst,3.,8,16,2) &&
            !birth(burst,5.5,0,16,2), "Burst outside its lifetime");
    const auto point = [&](unsigned slot,double t) {
        return evaluate(burst,birth(burst,t,slot,16,2).value(),{0,0,0,1});
    };
    require(point(0,2.).translation == point(3,2.).translation &&
            point(0,2.).translation != point(4,2.).translation &&
            point(0,2.).translation == point(0,62.).translation &&
            std::abs(point(0,2.).translation[1] - 50.76F) < .001F, "Burst parent or shared clock");
    require(point(0,2.1).scale != point(0,2.2).scale && point(0,5.45).opacity < .1F, "Pulse or fade");
    LoadedAsset pool;
    pool.hasSkin = true;
    pool.nodes.resize(8);
    for (unsigned i = 0; i < 8; ++i) {
        pool.jointNodes.push_back(i);
        pool.inverseBindMatrices.push_back(scene::identityMatrix());
    }
    const auto sample = [&](double time) {
        AssetPose pose;
        pose.local.resize(pool.nodes.size());
        sampleParticlePose(flower,pool,pose,time,2,scene::identityMatrix(),{0,0,1},{0,1,0});
        return pose;
    };
    require(sample(-1.).nodeWorldOpacities == std::vector<float>(8,0.F), "Clock unavailable");
    const auto active = sample(.25);
    require(active.nodeWorldOpacities[2] == 1 && active.nodeWorldOpacities[3] == 0 &&
            active.jointMatrices[0][13] < 0, "Particle palette upload");
    flower.enabled = false;
    require(sample(.25).nodeWorldOpacities == std::vector<float>(8,0.F), "Disabled emitter residue");
    auto child = project({{"birthSource","parent"},{"sourceSlots",4},{"inheritSize",true},{"rate",2.}});
    auto parent = project({{"rate",1.},{"lifetime",4.},{"speedMin",2.},{"speedMax",2.},{"sizeMin",3.},{"sizeMax",3.}});
    const auto at = [&](double time) { return particle_pose::spawn(child,&parent,time,1,8,2); };
    require(!at(.25) && at(.75) && at(.75)->origin[1] == -1.F && at(.75)->origin == at(.99)->origin &&
            at(.75)->size == 3.F && at(.75)->birth.age == .25, "Subemitter lost its birth pose");
    parent.enabled = false;
    require(!at(1.) && !particle_pose::spawn(child,nullptr,1.,1,8,2), "Orphaned subemitter");

    // Local -Z is up. Translation and non-uniform scale must not affect
    // gravity, nor should a child's orbital rotation spin the force.
    const auto model = scene::composeTrs({115,-25,77}, {-90,0,0}, {3,2,.5F});
    const auto worldPoint = [&](const E& e, double t, unsigned slot, const E* source = nullptr) {
        AssetPose pose;
        pose.local.resize(pool.nodes.size());
        sampleParticlePose(e,pool,pose,t,2,model,{0,0,1},{0,1,0},source);
        require(pose.nodeWorldOpacities[slot] > 0, "Expected a visible particle");
        const auto m = internal::multiply(model,pose.jointMatrices[slot]);
        return E::Vec3{m[12],m[13],m[14]};
    };
    const auto within = [](E::Vec3 a, E::Vec3 b) {
        for (unsigned i = 0; i < 3; ++i)
            if (!(std::abs(a[i]-b[i]) < .0001F)) return false;
        return true;
    };
    auto rocket = project({{"billboard",false},{"worldAcceleration",true},{"rate",0.},{"lifetime",2.},
                           {"launchVelocity",{0,0,-75}},{"launchAcceleration",{0,-19.62,0}}});
    auto sparks = rocket;
    sparks.flight = sparks.delay = 2.F;
    sparks.orbit = 1.7F;
    sparks.acceleration = {0,-1.962F,0};
    require(within(worldPoint(rocket,1.,0), {115,2.69F,77}) &&
            within(worldPoint(sparks,2.,0), {115,10.76F,77}) &&
            within(worldPoint(sparks,3.,0), {115,9.779F,77}), "World-space launch or child gravity drift");
    parent = project({{"rate",1.},{"lifetime",4.},{"worldAcceleration",true},{"acceleration",{0,-10,0}}});
    require(within(worldPoint(child,.75,1,&parent), {115,-26.25F,77}), "Birth source gravity drift");
    const auto local = project({{"acceleration",{0,-10,0}},{"lifetime",4.}});
    require(!local.worldAcceleration && within(worldPoint(local,.5,0), {115,-25,74.5F}),
            "Existing accelerations must stay local");

    pool.animations.resize(1);
    auto& path = pool.animations[0];
    path.channels.resize(1);
    path.samplers.resize(1);
    auto& curve = path.samplers[0].curve;
    curve.width = 3;
    curve.times = {0,.5F,1};
    curve.values = {0,0,0, 1,2,3, 2,0,0};
    flower = project({{"atlasFrames",2},{"atlasCycles",1},{"displacementClip",0},{"rate",1.}});
    for (unsigned i = 0; i <= 240; ++i) {
        const auto pose = sample(i / 60.);
        const unsigned visible = (i / 30) % 8;
        for (unsigned k = 0; k < 8; ++k)
            require(pose.nodeWorldOpacities[k] == (k == visible ? 1.F : 0.F), "Atlas frame gap or overlap");
        require(std::abs(pose.local[visible].translation[0] - (i % 60) / 30.F) < .00001F,
                "Atlas and displacement do not share particle age");
    }
    curve.times.back() = 2.F;
    bool rejected = false;
    try { (void)sample(.5); } catch (const std::invalid_argument&) { rejected = true; }
    require(rejected, "Unnormalized displacement clip");
    const auto mesh = project({{"billboard",false},{"alignDirection",true},{"direction",{0,1,0}}});
    const auto direction = evaluate(mesh,{0,0,0,1},{0,0,0,1}).rotation;
    require(std::abs(direction[0] - .70710678F) < .00001F && direction[0] == direction[3],
            "Mesh must align its forward axis with the source");
}
