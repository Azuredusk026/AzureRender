#include "assets/GltfLoader.hpp"
#include "render/RenderMath.hpp"
#include "runtime/LevelRenderSettings.hpp"
#include "runtime/SceneDocument.hpp"
#include <nlohmann/json.hpp>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <vector>

int main(int argc, char** argv) {
    using namespace azurerender::internal;
    if (argc != 2) return 2;
    const auto path = std::filesystem::temp_directory_path() /
        ("azure-mirrored-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".gltf");
    try {
        nlohmann::json document;
        std::ifstream(argv[1]) >> document;
        document["nodes"][0]["scale"] = {-1, 2, 3};
        { std::ofstream output(path); output << document; }
        const auto asset = loadGltfAsset(path.string());
        unsigned triangles = 0;
        for (std::size_t i=0; i+2<asset.indices.size(); i+=3) {
            const auto& a=asset.vertices.at(asset.indices[i]);
            const auto& b=asset.vertices.at(asset.indices[i+1]);
            const auto& c=asset.vertices.at(asset.indices[i+2]);
            const auto face=cross(subtract(b.position,a.position),subtract(c.position,a.position));
            if (dot(face,a.normal)<=0) throw std::runtime_error("Baked mirror triangle winding opposes its outward normal");
            ++triangles;
        }
        if (triangles!=12) throw std::runtime_error("Cube fixture triangle count");
        azurerender::RenderSettings settings;
        azurerender::decodeLevelRenderSettings(settings, {{"cameraNear",.2},{"cameraFar",500},{"shadowDistance",80}});
        const auto encoded=azurerender::encodeLevelRenderSettings(settings);
        if (encoded.at("cameraNear")!=.2F || encoded.at("cameraFar")!=500 || encoded.at("shadowDistance")!=80)
            throw std::runtime_error("Authored camera and shadow range were not retained");
        for (const auto& invalid : {nlohmann::json{{"cameraNear",0}}, nlohmann::json{{"cameraFar",.1}},
                nlohmann::json{{"cameraFar",5001}}, nlohmann::json{{"shadowDistance",501}}}) {
            bool rejected=false;
            try { azurerender::decodeLevelRenderSettings(settings,invalid); }
            catch(const std::invalid_argument&) { rejected=true; }
            if (!rejected || azurerender::encodeLevelRenderSettings(settings)!=encoded)
                throw std::runtime_error("Invalid camera range must retain active settings");
        }
        if (encoded.contains("shadowCascadeFractions"))
            throw std::runtime_error("Default level must preserve its serialized form");
        using Json = nlohmann::json;
        const Json fractions = {{"2", {.375}}, {"4", {.0625, .25, .5}}};
        azurerender::decodeLevelRenderSettings(settings, {{"shadowCascadeFractions", fractions}});
        const auto authored = azurerender::encodeLevelRenderSettings(settings);
        if (authored.at("shadowCascadeFractions") != fractions)
            throw std::runtime_error("Shadow cascade fraction roundtrip");
        for (const auto& invalid : std::vector<Json>{
                nullptr, false, Json::array(), Json::object(), {{"1", {.125}}}, {{"2", .25}},
                {{"2", {.25, .5}}}, {{"4", {.1, .2}}}, {{"4", {.1, .2, .3, .4}}},
                {{"2", {true}}}, {{"2", {"0.5"}}}, {{"2", {0}}}, {{"2", {1}}},
                {{"4", {.1, .1, .9}}}, {{"4", {.1, .9, .5}}}, {{"4", {.1, .2, 1.1}}},
                {{"2", {.25}}, {"4", {.2, .2000000001, .9}}}}) {
            bool rejected = false;
            try {
                azurerender::decodeLevelRenderSettings(settings, {{"shadowDistance", 65},
                                                                 {"shadowCascadeFractions", invalid}});
            } catch (const std::invalid_argument&) { rejected = true; }
            if (!rejected || azurerender::encodeLevelRenderSettings(settings) != authored)
                throw std::runtime_error("Invalid cascade settings must preserve both tiers and the distance");
        }
        auto scene=azurerender::SceneDocument::fromAsset(argv[1]);scene.renderSettings=settings;
        auto scenePath=path;scenePath.replace_extension(".azscene");scene.save(scenePath);
        const auto reopened=azurerender::SceneDocument::load(scenePath);
        if (azurerender::encodeLevelRenderSettings(reopened.renderSettings)!=authored)
            throw std::runtime_error("Scene camera and shadow ranges must survive save and load");
        const auto rejectExtension = [&](const char* payload) {
            scene.save(scenePath);
            std::ofstream(scenePath, std::ios::app) << "\nshadowCascadeFractions " << payload << '\n';
            try {
                (void)azurerender::SceneDocument::load(scenePath);
            } catch (const std::exception&) {
                return;
            }
            throw std::runtime_error("Unexpected .azscene cascade field accepted");
        };
        rejectExtension(R"({"2":[0.125]})");
        scene.renderSettings.shadow.cascadeFractions = {};
        scene.save(scenePath);
        if (azurerender::encodeLevelRenderSettings(azurerender::SceneDocument::load(scenePath).renderSettings) != encoded)
            throw std::runtime_error("Legacy scene camera range roundtrip");
        rejectExtension(R"({"4":[0.2,0.2,0.75]})");
        rejectExtension(R"({"2":[false]})");
        std::filesystem::remove(scenePath);
        std::filesystem::remove(path);
        std::cout << "Baked mirror retains twelve outward-facing triangles\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        std::filesystem::remove(path);
        return 1;
    }
}
