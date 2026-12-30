#pragma once
#include "assets/EnvironmentUnlit.hpp"
#include "assets/GltfLoader.hpp"
#include "assets/MaterialData.hpp"
#include "support/Check.hpp"

#include <filesystem>
#include <fstream>
#include <nlohmann/json.hpp>
#include <string>

inline void checkEnvironmentUnlitImport(const std::filesystem::path& root, nlohmann::json source, int texture) {
    using Json = nlohmann::json;
    const Json settings{{"schemaVersion", 1}, {"lightMix", .7}, {"normalizeLight", .5},
                        {"vertexColor", true}, {"baseIntensity", 1.5}};
    const Json profile{{"schemaVersion", 2}, {"class", "environment"}, {"environmentUnlit", settings}};
    const auto load = [&](const Json& p, const std::string& mode, int emission = -1) {
        source["materials"][0] = {
            {"name", "canopy"}, {"alphaMode", mode}, {"alphaCutoff", .25},
            {"pbrMetallicRoughness", {{"baseColorTexture", {{"index", texture}}}}},
            {"emissiveFactor", {.5, .25, 0}}, {"emissiveTexture", {{"index", emission < 0 ? texture : emission}}},
            {"extras", {{"azureRenderMaterial", p}}}};
        const auto file = root / "environment.gltf";
        std::ofstream(file) << source.dump();
        return loadGltfAsset(file.string()).materials.at(0);
    };
    const auto reject = [&](const Json& p, const std::string& mode = "MASK") {
        try { (void)load(p, mode); }
        catch (const std::exception& e) {
            AZURE_TEST_CHECK(std::string(e.what()).find("environment") != std::string::npos);
            return;
        }
        throw std::runtime_error("Invalid environment profile accepted");
    };
    const auto opaque = load(profile, "OPAQUE");
    AZURE_TEST_CHECK(opaque.materialClass == AssetMaterialClass::Environment);
    AZURE_TEST_CHECK(std::string(assetMaterialClassName(opaque.materialClass)) == "environment");
    AZURE_TEST_CHECK(opaque.materialFeatures == (MaterialFeatureUnlitSurface | MaterialFeatureEmissiveMask));
    AZURE_TEST_CHECK(opaque.emissiveStrength == .5F && opaque.environmentUnlit && opaque.environmentUnlit->vertexColor);
    AZURE_TEST_CHECK(opaque.environmentUnlit->lightMix == .7F && opaque.environmentUnlit->normalizeLight == .5F);
    AZURE_TEST_CHECK(opaque.environmentUnlit->baseIntensity == 1.5F && !opaque.environmentUnlit->ditherFade);
    const auto fixed = load(profile, "MASK");
    AZURE_TEST_CHECK(fixed.alphaMode == AssetAlphaMode::Mask && fixed.alphaCutoff == .25F);
    Json ordered = profile;
    ordered["environmentUnlit"]["ditherFade"] = 0;
    const auto hidden = load(ordered, "MASK");
    AZURE_TEST_CHECK(hidden.environmentUnlit->ditherFade == 0.F);
    const auto patch = [&](const Json& parameters, const Json& textures = Json::object()) {
        const auto data = azurerender::MaterialData::parse({
            {"schemaVersion", 2}, {"typeId", "azure.stylized"}, {"mode", "parameters"},
            {"parameters", parameters}, {"textures", textures}});
        return data.interpret([](const auto&) -> std::filesystem::path {
            throw std::runtime_error("Texture override should fail before image resolution");
        }, &hidden);
    };
    const auto edited = patch({{"baseColor", {1, 1, 1, .5}}, {"emissiveStrength", 0}, {"doubleSided", true}});
    AZURE_TEST_CHECK(edited.environmentUnlit == hidden.environmentUnlit && edited.doubleSided);
    AZURE_TEST_CHECK(edited.alphaMode == AssetAlphaMode::Mask && edited.alphaCutoff == hidden.alphaCutoff);
    AZURE_TEST_CHECK(edited.materialFeatures == MaterialFeatureUnlitSurface && edited.emissiveStrength == 0);
    const auto rejectPatch = [&](const Json& p, const Json& t = Json::object()) {
        try { (void)patch(p, t); }
        catch (const std::invalid_argument& e) {
            AZURE_TEST_CHECK(std::string(e.what()).find("environmentUnlit") != std::string::npos);
            return;
        }
        throw std::runtime_error("Irrelevant environment override accepted");
    };
    for (const auto* key : {"metallic", "roughness", "transmission", "toonAmount", "specularAmount", "rimAmount"})
        rejectPatch({{key, .1}});
    const auto id = "1870c2d7-1947-40ee-915b-f7b31428646f";
    rejectPatch(Json::object(), {{"normal", {{"usage", "normal"}, {"asset", id}}}});
    rejectPatch(Json::object(), {{"metallicRoughness", {{"usage", "roughness"}, {"asset", id}}}});
    reject(ordered, "OPAQUE");
    reject(profile, "BLEND");
    for (const auto& key : {"baseIntensity", "lightMix", "normalizeLight", "ditherFade", "schemaVersion",
                             "vertexColor", "unknown"}) {
        Json bad = ordered;
        bad["environmentUnlit"][key] = 17;
        reject(bad);
    }
    Json invalid = profile;
    invalid.erase("environmentUnlit");
    reject(invalid);
    invalid = profile;
    invalid["class"] = "generic";
    reject(invalid);
    invalid = profile;
    invalid["features"] = {"unlit-surface"};
    reject(invalid);
    invalid = profile;
    invalid["schemaVersion"] = 1;
    reject(invalid);

    // The same image may have independent minification and wrapping at each binding.
    source["textures"][texture].erase("sampler");
    const auto implicit = load(profile, "MASK");
    for (const auto slot : {0U, 3U})
        AZURE_TEST_CHECK(implicit.textureSettings[slot].describe() == AssetMaterial{}.textureSettings[slot].describe());
    source["samplers"] = Json::array({
        {{"minFilter", 9729}, {"magFilter", 9729}, {"wrapS", 10497}, {"wrapT", 33071}},
        {{"minFilter", 9984}, {"magFilter", 9729}, {"wrapS", 33648}, {"wrapT", 10497}}});
    const auto other = static_cast<int>(source["textures"].size());
    const auto image = source["textures"][texture].at("source");
    source["textures"][texture]["sampler"] = 0;
    source["textures"].push_back({{"source", image}, {"sampler", 1}});
    const auto sampled = load(ordered, "MASK", other);
    const auto& base = sampled.textureSettings[0];
    const auto& emission = sampled.textureSettings[3];
    AZURE_TEST_CHECK(base.colorSpace == "srgb" && base.filter == "linear" && base.mipPolicy == "none");
    AZURE_TEST_CHECK(base.wrapU == "repeat" && base.wrapV == "clamp");
    AZURE_TEST_CHECK(emission.colorSpace == "srgb" && emission.filter == "nearest" && emission.mipPolicy == "generate");
    AZURE_TEST_CHECK(emission.sampler(2, 1).effectiveMagFilter() == VK_FILTER_LINEAR);
    AZURE_TEST_CHECK(emission.wrapU == "mirror" && emission.wrapV == "repeat");
}
