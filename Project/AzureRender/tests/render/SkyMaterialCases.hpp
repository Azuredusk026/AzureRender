#pragma once
#include "runtime/Level.hpp"
#include "runtime/LevelSkyMaterial.hpp"
#include "runtime/LightingVariants.hpp"

namespace azurerender::tests {
inline void skyMaterialCases(const AssetDatabase& db, nlohmann::json level) {
    using Json = nlohmann::json;
    const auto expect = [](bool ok) {
        if (!ok) throw std::runtime_error("Invalid resident sky material");
    };
    auto& base = level["renderSettings"]["skyMaterial"];
    base = Json::parse(R"({
        "schemaVersion":1, "maxDimension":512,
        "maps":{"cloudTexture":{"asset":"assets:/data.txt","srgb":true},
                "starMap":{"asset":"assets:/data.txt"}},
        "sky":{"stars":[32,16,1],"galaxyIntensity":1,"domeRadius":0.4,"domeCenter":[0.49,0.52],
               "domeRotationDegrees":90,"starTiling":4,"galaxyTiling":[10,8,6]},
        "clouds":{"coverage":0,"mainScale":22.1,"detailScale":1.81},
        "fog":{"density":1,"color3":[0.1,0.2,0.6,0.5],"distances":[5,12,20,39.2]}
    })");
    auto& rows = level["lightingVariants"]["entries"];
    rows[1]["lightingScenario"]["sky"]["material"] = {{"clouds", {{"coverage", 2}}}, {"fog", {{"density", .5}}}};
    auto parsed = Level::parse(level, db);
    const auto& first = *parsed.lightingVariants->entries.at(0).settings.sky.material;
    const auto& second = *parsed.lightingVariants->entries.at(1).settings.sky.material;
    expect(first.images == second.images && first.images == parsed.scene.renderSettings.sky.material->images);
    expect(!first.images->srgb[0] && first.images->srgb[5] &&
           first.images->files[0] == db.resolveReference("assets:/data.txt"));
    expect(first.fog.density == 1 && first.clouds.coverage == 0 && second.fog.density == .5F &&
           second.clouds.coverage == 2);
    expect(second.sky.stars[0] == 32 && first.fog.distances == second.fog.distances &&
           second.clouds.mainScale == 22.1F);
    expect(first.fog.colors[2][3] == .5F && first.images->maxDimension == 512);
    expect(parsed.resourceKey.find(first.images->fingerprint) != std::string::npos);
    expect(second.sky.dome.radius == .4F && first.sky.dome.center[1] == .52F &&
           second.sky.dome.rotationDegrees == 90 && first.sky.starTiling == 4 && second.sky.galaxyTiling[1] == 8);
    expect(first.clouds.dome.radius == 0 && second.clouds.cutoff == .5F);
    expect(first.sky.dome.worldRadius == 0 && second.clouds.dome.worldRadius == 0);
    auto anchored = level;
    auto& anchor = anchored["renderSettings"]["skyMaterial"];
    anchor["maps"]["skyDomeUvOffsetMap"] = {{"asset", "assets:/data.txt"}};
    anchor["maps"]["cloudDomeUvOffsetMap"] = {{"asset", "assets:/data.txt"}, {"srgb", false}};
    anchor["sky"]["domeWorldCenter"] = {-2, 3, 4};
    anchor["sky"]["domeWorldRadius"] = 8;
    anchored["lightingVariants"]["entries"][1]["lightingScenario"]["sky"]["material"]["clouds"]
            ["domeWorldRadius"] = 45;
    const auto shells = Level::parse(anchored, db);
    const auto& primary = *shells.lightingVariants->entries.at(0).settings.sky.material;
    const auto& alternate = *shells.lightingVariants->entries.at(1).settings.sky.material;
    expect(primary.images == alternate.images && primary.images->fingerprint != first.images->fingerprint);
    expect(primary.sky.dome.worldCenter[0] == -2 && alternate.sky.dome.worldRadius == 8);
    expect(primary.clouds.dome.worldRadius == 0 && alternate.clouds.dome.worldRadius == 45);
    const auto mapped = encodeSkyMaterial(alternate);
    expect(encodeSkyMaterial(*decodeSkyMaterial(mapped)) == mapped);
    auto procedural = encodeSkyMaterial(second);
    procedural["maps"].erase("cloudTexture");
    procedural["clouds"]["domeRadius"] = .3;
    procedural["clouds"]["cutoff"] = .65;
    auto dome = decodeSkyMaterial(procedural);
    expect(dome->clouds.dome.radius == .3F && dome->clouds.cutoff == .65F);
    auto canonical = encodeSkyMaterial(second);
    expect(!canonical.at("sky").contains("domeWorldRadius") &&
           !canonical.at("clouds").contains("domeWorldCenter"));
    expect(encodeSkyMaterial(*decodeSkyMaterial(canonical)) == canonical);
    expect(!canonical.at("maps").at("starMap").contains("mipFilter") &&
           !canonical.at("maps").at("starMap").contains("authoredMips"));
    auto authored = level;
    auto& star = authored["renderSettings"]["skyMaterial"]["maps"]["starMap"];
    star["authoredMips"] = true;
    const auto authoredKey = Level::parse(authored, db).resourceKey;
    expect(authoredKey != parsed.resourceKey);
    star["mipFilter"] = "nearest";
    const auto nearest = Level::parse(authored, db);
    expect(nearest.resourceKey != authoredKey && nearest.resourceKey != parsed.resourceKey);
    const auto& variant = *nearest.lightingVariants->entries.at(1).settings.sky.material;
    expect(variant.images->authoredMips[0] && variant.images->nearestMip[0]);
    expect(encodeSkyMaterial(variant).at("maps").at("starMap") == star);
    base["maps"]["cloudTexture"]["srgb"] = false;
    expect(Level::parse(level, db).resourceKey != parsed.resourceKey);
    const auto reject = [&](auto mutate) {
        auto invalid = level;
        mutate(invalid["renderSettings"]["skyMaterial"],
               invalid["lightingVariants"]["entries"][1]["lightingScenario"]["sky"]["material"]);
        try {
            (void)Level::parse(invalid, db);
        } catch (const std::exception&) {
            return;
        }
        throw std::runtime_error("Invalid sky material accepted");
    };
    reject([](auto& b, auto&) { b["schemaVersion"] = 2; });
    reject([](auto& b, auto&) { b["maps"]["unexpected"] = {{"asset", "assets:/data.txt"}}; });
    reject([](auto& b, auto&) { b["maps"]["starMap"]["asset"] = "assets:/missing.png"; });
    reject([](auto& b, auto&) { b["maps"]["starMap"]["srgb"] = 1; });
    reject([](auto& b, auto&) { b["maps"]["starMap"]["authoredMips"] = 1; });
    reject([](auto& b, auto&) { b["maps"]["starMap"]["mipFilter"] = "cubic"; });
    reject([](auto& b, auto&) { b["maps"]["starMap"]["mipFilter"] = 1; });
    reject([](auto& b, auto&) {
        b["maps"]["cloudDomeUvOffsetMap"] = {{"asset", "assets:/data.txt"}, {"authoredMips", true}};
    });
    for (const auto* key : {"skyDomeUvOffsetMap", "cloudDomeUvOffsetMap"})
        reject([&](auto& b, auto&) { b["maps"][key] = {{"asset", "assets:/data.txt"}, {"srgb", true}}; });
    reject([](auto& b, auto&) { b["sky"]["domeWorldRadius"] = -1; });
    reject([](auto&, auto& v) { v["clouds"]["domeWorldCenter"] = {1, 2}; });
    reject([](auto& b, auto&) { b["maps"].erase("cloudTexture"); });
    reject([](auto& b, auto&) { b["maxDimension"] = 1; });
    reject([](auto& b, auto&) { b["fog"]["distances"] = {1, 3, 3, 4}; });
    reject([](auto&, auto& v) { v["fog"]["color1"] = {0, 0, 0, 2}; });
    reject([](auto&, auto& v) { v["clouds"]["coverage"] = 4.1; });
    reject([](auto&, auto& v) { v["sky"]["stars"] = {1, 2}; });
    reject([](auto&, auto& v) { v["clouds"]["unknown"] = 1; });
    reject([](auto&, auto& v) { v["clouds"]["cutoff"] = 1.1; });
    reject([](auto&, auto& v) { v["sky"]["domeRadius"] = -.1; });
    reject([](auto&, auto& v) { v["sky"]["domeCenter"] = {0, 0, 1}; });
    reject([](auto&, auto& v) { v["sky"]["galaxyTiling"] = {2, 3, 0}; });
    reject([](auto&, auto& v) { v["maps"] = Json::object(); });
}
} // namespace azurerender::tests
