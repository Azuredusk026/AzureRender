#pragma once

#include "assets/MaterialSurfaceProfile.hpp"
#include "assets/MaterialData.hpp"
#include "assets/MaterialOrigin.hpp"
#include "ToonEmissionTrackTests.hpp"
#include "render/MaterialPipelinePolicy.hpp"
#include <filesystem>
#include <fstream>
#include <nlohmann/json.hpp>

// Reuse the public glTF geometry and a known 2x2 RGBA image, with no imported game data.
inline void checkStylizedToonImport(const std::filesystem::path& root, nlohmann::json source, int texture) {
    using namespace azurerender;
    using Json = nlohmann::json;
    Json controls = {
        {"schemaVersion", 1}, {"shadowColor", {.586, .609, .738}}, {"shadowBorder", .6},
        {"shadowBlur", 0}, {"shadow2ndBlur", .035}, {"shadow3rdBlur", .007},
        {"shadow2ndColor", {.616, .64, .777, 1}}, {"shadow3rdColor", {.25, .21, .32, .5}},
        {"shadowReceive", .75}, {"shadowStrength", 1}, {"shadowEnvStrength", .5},
        {"shadowMaskScale", {1.309, 1000, 1}}, {"shadowMaskBias", {0, 10, 0}},
        {"lightMinLimit", .1}, {"lightMaxLimit", .8}, {"asUnlit", .15},
        {"rimColor", {.7, .5, .6, 1}}, {"rimFresnelPower", 3.5}, {"rimIndirRange", .66},
        {"backlightColor", {1, .75, .5}}, {"matcapBlendMode", "multiply"}, {"specularToon", true},
        {"outlineWidth", .223}, {"outlineColor", {.2, .3, .4}}};
    for (const auto* name : StylizedToon::textureNames) controls[name] = texture;
    const Json profile = {{"schemaVersion", 2}, {"class", "fabric"}, {"stylizedToon", controls}};
    auto load = [&](const Json& value, const char* mode = "MASK", bool staticEmitter = false, Json anchor = nullptr) {
        auto& m = source["materials"][0];
        m = {{"name", "ToonTest"}, {"alphaMode", mode}, {"normalTexture", {{"index", texture}}},
             {"extras", {{"azureRenderMaterial", value}}}};
        if (!anchor.is_null()) m["extras"]["azureProbeAnchor"] = anchor;
        if (staticEmitter) {
            source.erase("animations");
            source.erase("skins");
            for (auto& node : source["nodes"]) {
                node.erase("skin");
                node.erase("weights");
            }
            auto& mesh = source["meshes"][0];
            mesh.erase("weights");
            for (auto& draw : mesh["primitives"]) {
                draw.erase("targets");
                auto& attributes = draw["attributes"];
                attributes.erase("JOINTS_0");
                attributes.erase("WEIGHTS_0");
                attributes["TEXCOORD_1"] = attributes.at("TEXCOORD_0");
            }
            m["extras"]["azureLightmap"] = {{"schemaVersion", 1}, {"texture", texture}, {"intensity", .25}};
            m["emissiveFactor"] = {1., .5, 0.};
            m["emissiveTexture"] = {{"index", texture}};
            m["extensions"]["KHR_materials_emissive_strength"] = {{"emissiveStrength", 2.}};
        }
        const auto file = root / "toon.gltf";
        std::ofstream(file) << source.dump();
        auto model = loadGltfAsset(file.string());
        return std::move(model.materials.at(0));
    };
    const auto require = [](bool valid, const char* field) {
        if (!valid) throw std::runtime_error(std::string("stylizedToon contract: ") + field);
    };
    const auto material = load(profile);
    const auto rows = packMaterialSurfaceProfile(material).rows;
    require(material.stylizedToon && !material.angelRing && !material.softShadow, "exclusive shading");
    auto override = MaterialData::defaults("azure.pbr");
    override.parameterOverride = true;
    override.parameters = {{"roughness", .2}};
    bool rejected = false;
    try { (void)override.interpret([](const std::string&) { return std::filesystem::path{}; }, &material); }
    catch (const std::invalid_argument& e) { rejected = std::string(e.what()).find("stylizedToon") != std::string::npos; }
    require(rejected, "PBR parameter overrides must preserve mask channels");
    require(rows[22][1] == 2 && rows[22][0] == 0 && rows[4][0] == 0 && rows[4][1] == .035F &&
            rows[4][2] == .007F && rows[4][3] == 3, "hard edge, soft bands, MatCap");
    require(std::abs(rows[0][0] - .3025F) < .001F && rows[0][2] > rows[0][1] &&
            rows[2][3] == .5F && rows[5][2] == .75F && rows[7][1] == 1000 && rows[8][1] == 10,
            "linear tint, inherited visibility, AO remap");
    require(rows[21][1] == .1F && rows[21][2] == .8F && rows[8][3] == .15F &&
            rows[12][3] == 3.5F && rows[12][0] == .66F, "light limits and Fresnel");
    require(rows[18][3] == 509 && material.outlineSurface.present && material.outlineSurface.width == .223F &&
            material.outlineSurface.color[0] < .04F, "texture flags and geometric outline");
    for (unsigned slot = 2; slot < 9; ++slot) {
        const auto& settings = material.textureSettings[slot];
        require(settings.colorSpace == (slot == 2 || slot == 4 ? "linear" : "srgb"), "map encoding");
    }
    require(material.metallicRoughnessPixels.at(2) == 255 && material.metallicRoughnessPixels.at(1) == 128 &&
            material.faceSdf.width == 2 && !material.faceSdf.present && material.shadowColorLutWidth == 2 &&
            material.matcapWidth == 2 && material.hairDataWidth == 2, "unaltered channels and map ownership");

    Json encoded = profile;
    encoded["stylizedToon"]["textureColorSpaces"] = {{"shadowBorderMask", "srgb"}, {"rimColorTex", "linear"}};
    const auto custom = load(encoded);
    require(custom.textureSettings[2].colorSpace == "srgb" && custom.textureSettings[7].colorSpace == "linear"
            && custom.textureSettings[4].colorSpace == "linear" && custom.textureSettings[6].colorSpace == "srgb"
            && custom.metallicRoughnessPixels == material.metallicRoughnessPixels,
            "per-slot encoding on shared image");
    const Json minimal = {{"schemaVersion", 2}, {"class", "generic"}, {"stylizedToon", {{"schemaVersion", 1}}}};
    auto painted = minimal;
    painted["stylizedToon"]["shadowMainStrength"] = .25;
    auto anchored = load(painted, "OPAQUE", false, 0);
    require(materialOriginNode(anchored) == 0 && !materialOriginNode(material), "mesh-local probe origin");
    require(anchored.stylizedToon->shadowMainStrength == .25F &&
            packMaterialSurfaceProfile(anchored).rows[18][3] == float(512U | (1024U << 10)),
            "per-renderer probe and shadow albedo");
    for (const auto& id : Json::array({-1, .5, true, 100000})) {
        bool failed = false;
        try { (void)load(painted, "OPAQUE", false, id); }
        catch (const std::invalid_argument& e) {
            failed = std::string(e.what()).find("azureProbeAnchor") != std::string::npos;
        }
        require(failed, "invalid probe anchor");
    }
    const auto plain = load(minimal, "OPAQUE");
    require(plain.stylizedToon->receiveLocalShadows, "default local light shadows");
    require(!plain.stylizedToon->aaStrength, "implicit centered coverage");
    for (float strength : {0.F, .5F, 1.F}) {
        auto authored = minimal;
        authored["stylizedToon"]["aaStrength"] = strength;
        const auto withCoverage = load(authored);
        require(withCoverage.stylizedToon->aaStrength == strength, "explicit coverage strength");
        require(packMaterialSurfaceProfile(withCoverage).rows == packMaterialSurfaceProfile(plain).rows,
                "coverage has no effect on material texture or response rows");
    }
    require(!plain.stylizedToon->rimBackfaceMask && !plain.stylizedToon->backlightBackfaceMask,
            "unmasked double-sided defaults");
    for (bool rim : {false, true}) {
        auto edges = minimal;
        edges["stylizedToon"].update(Json{{"rimBackfaceMask", rim}, {"backlightBackfaceMask", !rim}});
        const auto masked = load(edges);
        require(masked.stylizedToon->rimBackfaceMask == rim &&
                masked.stylizedToon->backlightBackfaceMask != rim && masked.stylizedToon->receiveLocalShadows,
                "independent backface controls");
    }
    auto distanceOnly = minimal;
    distanceOnly["stylizedToon"]["receiveLocalShadows"] = false;
    const auto localReceiver = load(distanceOnly);
    require(!localReceiver.stylizedToon->receiveLocalShadows &&
            localReceiver.stylizedToon->shadow.receive == plain.stylizedToon->shadow.receive,
            "local shadows independent of main reception");
    const auto noCap = packMaterialSurfaceProfile(plain).rows;
    require(noCap[16][3] == 0 && rows[16][3] == 1, "infer MatCap from image binding");
    auto response = minimal;
    response["stylizedToon"].update(Json{
        {"matcapEnabled", true}, {"matcapEnableLighting", 1}, {"matcapMainStrength", 1},
        {"matcapBlendMode", "multiply"}, {"shadowPostAO", true}, {"backfaceForceShadow", 1},
        {"applyReflection", false}, {"applySpecular", false}, {"shadowMainStrength", 1}});
    const auto full = packMaterialSurfaceProfile(load(response)).rows;
    require(full[4][3] == 16777215.F && full[16] == StylizedToon::Color{1, 1, 1, 1} &&
            full[18][3] == float((1U << 23) | 2U | (4096U << 10)), "white unassigned MatCap and mask bits");
    response["stylizedToon"].update(Json{
        {"matcapEnabled", false}, {"matcapTex", texture}, {"matcapMainStrength", .408},
        {"matcapEnableLighting", 0}, {"applySpecular", true}, {"backfaceForceShadow", .5}});
    const auto direct = packMaterialSurfaceProfile(load(response)).rows;
    require(direct[16][3] == 0 && direct[18][3] == float(32U | 2U | (4096U << 10)) &&
            direct[4][3] == float(7U | (52U << 10) | (64U << 17)), "independent MatCap and direct specular");
    response["stylizedToon"].update(Json{{"applySpecular", false}, {"applyReflection", true}});
    require(packMaterialSurfaceProfile(load(response)).rows[18][3] ==
            float((1U << 23) | 32U | (4096U << 10)), "environment without direct specular");
    auto radiant = minimal;
    radiant["stylizedToon"]["reflectionColor"] = {1.5, 1., .5, .25};
    const auto reflected = packMaterialSurfaceProfile(load(radiant, "OPAQUE")).rows[17];
    require(std::abs(reflected[0] - 2.4400615F) < 1e-5F && reflected[1] == 1.F &&
            std::abs(reflected[2] - .21404114F) < 1e-5F && reflected[3] == .25F, "HDR color and linear weight");
    require(plain.stylizedToon && !plain.outlineSurface.present && !ordinaryOpaqueMaterial(plain) &&
            !specializedLitSurface(plain) && plain.stylizedToon->flags() == 0, "generic routing");
    auto reject = [&](Json invalid, const char* mode = "MASK") {
        try { (void)load(invalid, mode); }
        catch (const std::exception& error) {
            require(std::string(error.what()).find("stylizedToon") != std::string::npos, "diagnostic");
            return;
        }
        require(false, "invalid input accepted");
    };
    for (const auto& bad : Json::array({Json{{"schemaVersion", 3}}, Json{{"shadowColor", {1, 0}}},
            Json{{"shadowBorderMask", texture}, {"textureColorSpaces", {{"shadowBorderMask", "gamma"}}}},
            Json{{"textureColorSpaces", {{"rimColorTex", "srgb"}}}},
            Json{{"textureColorSpaces", {{"invalidMap", "srgb"}}}},
            Json{{"textureColorSpaces", 1}},
            Json{{"applyReflection", 0}}, Json{{"applySpecular", 1}}, Json{{"shadowPostAO", "true"}},
            Json{{"receiveLocalShadows", 0}},
            Json{{"aaStrength", -0.01}}, Json{{"aaStrength", 1.01}},
            Json{{"aaStrength", nullptr}}, Json{{"aaStrength", true}},
            Json{{"rimBackfaceMask", "true"}}, Json{{"backlightBackfaceMask", 1}},
            Json{{"matcapEnabled", nullptr}}, Json{{"matcapMainStrength", 1.01}},
            Json{{"matcapEnableLighting", -.1}}, Json{{"backfaceForceShadow", true}},
            Json{{"rimBorder", true}}, Json{{"shadowBlur", -.01}}, Json{{"shadowBorderMask", -1}},
            Json{{"reflectionColor", {16.1, 1, 1}}}, Json{{"rimColor", {2, 1, 1, 1.1}}},
            Json{{"shadowColor", {1.01, 1, 1}}}, Json{{"shadowMainStrength", 1.01}},
            Json{{"rimShadeMask", 0.5}}, Json{{"matcapTex", 100000}}, Json{{"lightMinLimit", 1.2}},
            Json{{"rimColour", 1}}, Json{{"outlineTex", 0}}, Json{{"shadowMaskBias", {0, 0}}}})) {
        auto invalid = minimal;
        invalid["stylizedToon"].update(bad);
        reject(invalid);
    }
    auto invalid = profile;
    invalid["softShadow"] = Json::object();
    reject(invalid);
    reject(profile, "BLEND");
    auto animated = minimal;
    animated["stylizedToon"]["emissionColorTrack"] = checkToonEmissionTrack();
    reject(animated); // The base material supplies no emissive radiance.
    const auto fixture = load(animated, "OPAQUE", true);
    require(fixture.stylizedToon->emissionColorTrack &&
            fixture.stylizedToon->emissionColorTrack->sample(1) == ToonEmissionTrack::Color{.5F, .5F, .5F} &&
            fixture.emissiveStrength == 2.F && !plain.stylizedToon->emissionColorTrack,
            "material emission track, HDR multiplier and absent default");
    // A single image can back three distinct views, each with independent UVs and encoding.
    auto receiver = minimal;
    receiver["stylizedToon"]["shadowBorderMask"] = texture;
    auto lamp = load(receiver, "OPAQUE", true);
    require(lamp.lightmap && lamp.stylizedToon && lamp.emissiveStrength == 2.F &&
            lamp.textureSettings[3].colorSpace == "srgb" && lamp.textureSettings[4].colorSpace == "linear" &&
            lamp.textureSettings[4].wrapU == "clamp" && lamp.styleMaskWidth == 2 &&
            lamp.specularEmissivePixels.at(2) == 0 && lamp.styleMaskPixels.at(2) == 255 &&
            packMaterialSurfaceProfile(lamp).rows[22][1] == 3.25F, "emission with UV1 indirect lighting");
    lamp.lightmap->intensity = 0;
    require(packMaterialSurfaceProfile(lamp).rows[22][1] == 3.F, "black lightmap is distinct from probes");
    for (const auto& conflict : {"outlineTex", "rimShadeMask"}) {
        auto occupied = receiver;
        occupied["stylizedToon"]["outlineWidth"] = .3;
        occupied["stylizedToon"][conflict] = texture;
        try { (void)load(occupied, "OPAQUE", true); }
        catch (const std::invalid_argument& error) {
            require(std::string(error.what()).find(conflict) != std::string::npos, "slot conflict diagnostic");
            continue;
        }
        require(false, "occupied texture slot accepted");
    }
}
