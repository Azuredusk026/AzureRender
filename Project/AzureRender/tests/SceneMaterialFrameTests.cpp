#include "render/scene_passes/SceneMaterialFrame.hpp"
#include "render/ReferenceObjectRasterUniforms.hpp"
#include "scenes/mesh/MeshShaderData.hpp"
#include "rhi/SpirvInterface.hpp"
#include "resources/BinaryFile.hpp"
#include <nlohmann/json.hpp>
#include <set>
#include "support/Check.hpp"

#include <array>
#include <cstdint>
#include <cstring>
#include <iostream>

using namespace azurerender;

namespace {
std::uint32_t bits(float value) {
    std::uint32_t word;
    std::memcpy(&word, &value, sizeof(word));
    return word;
}

// The shader consumes 32 words. Keep the expected values independent of C++ field offsets.
void verifyLayout() {
    AssetMaterial source;
    source.alphaCutoff = 0.25F;
    source.alphaMode = AssetAlphaMode::Mask;
    source.emissiveStrength = 2.F;
    source.showcasePlatform = 3.F;
    source.aoColor = {4, 5, 6, 7};
    source.lamShadowColor = {8, 9, 10, 11};
    source.matcapColor = {12, 13, 14, 15};
    source.hairViewParameters = {-12, -13, -14, -15};
    source.hairParameters = {16, 17, 18, 19};
    source.styleParameters = {20, 21, 22, 23};
    source.featureParameters = {24, 25, 26, 27};
    source.materialClass = AssetMaterialClass::Hair;
    source.materialFeatures = MaterialFeatureHairAnisotropy;
    source.materialProfileVersion = 2;

    std::array<std::uint32_t, 32> expected{bits(0.25F), 1};
    for (std::size_t i = 2; i < 28; ++i) {
        const auto value = static_cast<float>(i);
        expected[i] = bits(i >= 12 && i < 16 ? -value : value);
    }
    expected[28] = 3;
    expected[29] = 2;
    expected[30] = 2;
    expected[31] = 74;
    const MaterialPushConstants shadow(source, 37);
    AZURE_TEST_CHECK(std::memcmp(&shadow, expected.data(), sizeof(expected)) == 0);

    const SceneMaterialFrame frame{true, true};
    auto main = frame.push(source, 37);
    expected[29] |= 0xc0000000U;
    AZURE_TEST_CHECK(std::memcmp(&main, expected.data(), sizeof(expected)) == 0);
    main.select();
    main.select();
    expected[31] |= 1;
    AZURE_TEST_CHECK(std::memcmp(&main, expected.data(), sizeof(expected)) == 0);

    source.materialClass = AssetMaterialClass::Generic;
    source.alphaMode = AssetAlphaMode::Blend;
    const auto glass = frame.push(source, 0);
    AZURE_TEST_CHECK(glass.matcapColor == source.matcapColor);
    AZURE_TEST_CHECK(glass.materialFeatures == 0x40000002U);
    AZURE_TEST_CHECK(glass.indexAndSelection == 0);
    AZURE_TEST_CHECK(glass.alphaCutoff == source.alphaCutoff);
    auto toon = std::make_shared<StylizedToon>();
    source.stylizedToon = toon;
    const auto withShadow = frame.push(source, 37);
    toon->receiveLocalShadows = false;
    const auto distanceOnly = frame.push(source, 37);
    AZURE_TEST_CHECK(withShadow.styleParameters[3] == 1 && distanceOnly.styleParameters[3] == 0);
    auto restored = distanceOnly;
    restored.styleParameters[3] = 1;
    AZURE_TEST_CHECK(std::memcmp(&restored, &withShadow, sizeof(restored)) == 0);
    for (unsigned word = 0; word < 8; ++word) {
        toon->receiveLocalShadows = (word & 1U) != 0;
        toon->rimBackfaceMask = (word & 2U) != 0;
        toon->backlightBackfaceMask = (word & 4U) != 0;
        auto masked = frame.push(source, 37);
        AZURE_TEST_CHECK(masked.styleParameters[3] == static_cast<float>(word));
        masked.styleParameters[3] = 1;
        AZURE_TEST_CHECK(std::memcmp(&masked, &withShadow, sizeof(masked)) == 0);
        for (float strength : {0.F, .5F, 1.F}) {
            toon->aaStrength = strength;
            auto scaled = frame.push(source, 37);
            const unsigned code = static_cast<unsigned>(scaled.styleParameters[3]);
            AZURE_TEST_CHECK((code & 7U) == word);
            AZURE_TEST_CHECK((code >> 3U) == (strength == 0 ? 1U : strength == 1 ? 65536U : 32769U));
            scaled.styleParameters[3] = 1;
            AZURE_TEST_CHECK(std::memcmp(&scaled, &withShadow, sizeof(scaled)) == 0);
        }
        toon->aaStrength.reset();
    }
    source.stylizedToon.reset();
    source.materialClass = AssetMaterialClass::Overlay;
    AZURE_TEST_CHECK(frame.push(source, 0).materialFeatures == 2);
    AZURE_TEST_CHECK(source.materialFeatures == 2);
}
void verifyEnvironmentFrame() {
    EnvironmentUnlit env;
    const std::array<float, 3> daylight{3.F, 4.F, 0.F};
    AZURE_TEST_CHECK((env.baseMultiplier(daylight) == std::array<float, 3>{.6F, .8F, 0.F}));
    AZURE_TEST_CHECK((env.baseMultiplier({}) == std::array<float, 3>{}));
    env.lightMix = .5F;
    env.normalizeLight = .5F;
    env.baseIntensity = 2.F;
    env.vertexColor = true;
    env.ditherFade = .625F;
    AssetMaterial asset;
    asset.alphaMode = AssetAlphaMode::Mask;
    asset.alphaCutoff = .25F;
    asset.materialClass = AssetMaterialClass::Environment;
    asset.materialFeatures = MaterialFeatureUnlitSurface;
    asset.environmentUnlit = std::make_shared<const EnvironmentUnlit>(env);
    asset.emissiveStrength = .75F;
    SceneMaterialFrame frame{false, false};
    frame.surfaceRadiance = daylight;
    auto lit = frame.push(asset, 1);
    AZURE_TEST_CHECK(lit.alphaMode == MaterialCutout::kBayer4 && lit.alphaCutoff == .625F);
    AZURE_TEST_CHECK((lit.styleParameters == std::array<float, 4>{2.8F, 3.4F, 1.F, 1.F}));
    AZURE_TEST_CHECK(lit.featureParameters[0] == 0.F && lit.emissiveStrength == .75F);
    frame.surfaceRadiance = {};
    const auto dark = frame.push(asset, 1);
    AZURE_TEST_CHECK((dark.styleParameters == std::array<float, 4>{1, 1, 1, 1}));
    AZURE_TEST_CHECK(lit.styleParameters[0] == 2.8F && dark.emissiveStrength == .75F);
    env.ditherFade.reset();
    asset.environmentUnlit = std::make_shared<const EnvironmentUnlit>(env);
    const auto fixed = frame.push(asset, 1);
    AZURE_TEST_CHECK(fixed.alphaMode == 1 && fixed.alphaCutoff == .25F);
}

void verifyEmissionFrame() {
    using Json = nlohmann::json;
    const Json settings{{"interpolation", "linear"}, {"colorSpace", "linear"}, {"loop", true},
                        {"keys", Json::array({Json{{"time", 0}, {"value", {1, 0, .25}}},
                                              Json{{"time", 1}, {"value", {0, 1, .75}}}})}};
    auto make = [&](double offset, bool receive, bool renderer = false) {
        auto input = settings;
        input["offsetSeconds"] = offset;
        if (renderer) {
            input["binding"] = "renderer";
            input["restColor"] = {.75, .125, 1};
        }
        auto profile = std::make_shared<StylizedToon>();
        profile->receiveLocalShadows = receive;
        profile->emissionColorTrack = std::make_shared<const ToonEmissionTrack>(
            ToonEmissionTrack::read(input, "test"));
        AssetMaterial material;
        material.stylizedToon = std::move(profile);
        material.emissiveStrength = 2;
        material.materialProfileVersion = 2;
        material.materialFeatures = MaterialFeatureEmissiveMask;
        return material;
    };
    std::vector<AssetMaterial> first(3), second(2);
    first[0].stylizedToon = std::make_shared<StylizedToon>();
    first[1] = make(0, false);
    first[2] = make(0, false, true);
    second[1] = make(.5, true);
    SceneEmissionTracks bindings;
    bindings.append(0, first);
    bindings.append(first.size(), second);
    const SceneMaterialFrame start{false, false, bindings.sample(0)};
    const SceneMaterialFrame later{false, false, bindings.sample(.25)};
    AZURE_TEST_CHECK(start.emission.samples.size() == 2);
    AZURE_TEST_CHECK((start.push(first[0], 0).styleParameters == StylizedToon::Color{1, 1, 1, 1}));
    const auto unchanged = start.push(first[1], 1);
    AZURE_TEST_CHECK((unchanged.styleParameters == StylizedToon::Color{1, 0, .25F, 0}));
    AZURE_TEST_CHECK((start.push(second[1], 4).styleParameters == StylizedToon::Color{.5F, .5F, .5F, 1}));
    const auto current = later.push(first[1], 1);
    AZURE_TEST_CHECK((current.styleParameters == StylizedToon::Color{.75F, .25F, .375F, 0}));
    AZURE_TEST_CHECK(current.emissiveStrength == 2 && current.materialFeatures == unchanged.materialFeatures);
    AZURE_TEST_CHECK(current.indexAndSelection == 2 && second[1].emissiveStrength == 2);
    const auto& shared = first[2];
    const auto idle = StylizedToon::Color{.75F, .125F, 1.F, 0.F};
    auto draw = later.push(shared, 2);
    AZURE_TEST_CHECK(draw.styleParameters == idle);
    scene::MaterialEmission control;
    control.gain = .75F;
    control.trackStartSeconds = 10.F;
    const auto render = [&](const AssetMaterial& material, MaterialPushConstants& push, double t) {
        push.applyEmission(material, {control.gain, instanceEmission(material, control, t)});
    };
    render(shared, draw, 10.25);
    AZURE_TEST_CHECK(draw.styleParameters == idle && draw.emissiveStrength == 1.5F);
    control.playColorTrack = true;
    render(shared, draw, 9.75);
    AZURE_TEST_CHECK(draw.styleParameters == idle);
    render(shared, draw, 10.25);
    AZURE_TEST_CHECK(draw.styleParameters == current.styleParameters && draw.emissiveStrength == 1.5F);
    control.trackStartSeconds = 10.25F;
    render(shared, draw, 10.25);
    AZURE_TEST_CHECK(draw.styleParameters == unchanged.styleParameters);
    draw.applyEmission(shared, {});
    AZURE_TEST_CHECK(draw.styleParameters == idle && draw.emissiveStrength == 2.F);
    auto global = current;
    render(first[1], global, 10.25);
    AZURE_TEST_CHECK(global.styleParameters == current.styleParameters && global.emissiveStrength == 1.5F);
    control.trackStartSeconds = -1.F;
    bool badClock = false;
    try { (void)instanceEmission(shared, control, 10.25); }
    catch (const std::invalid_argument&) { badClock = true; }
    AZURE_TEST_CHECK(badClock);
    bool duplicate = false;
    try { bindings.append(3, second); }
    catch (const std::logic_error&) { duplicate = true; }
    AZURE_TEST_CHECK(duplicate);
    bindings.clear();
    AZURE_TEST_CHECK(bindings.sample(0).samples.empty());
    AZURE_TEST_CHECK(start.push(first[1], 1).styleParameters == unchanged.styleParameters);
}

using Interface = rhi::SpirvInterface;
using Field = std::pair<const char*, const void*>;

// Compare the offsets published by the compiler to actual native objects.
// The CPU frame struct itself has no binary contract.
void checkBlocks(const Interface& shader, std::set<std::string>& seen) {
    const mesh::FrameUniformValues inputs{};
    const SceneReferenceObjectShadowRasterArray pages{};
    std::set<std::string> declared;
    const auto record = [&](const char* type, const void* base, std::initializer_list<Field> fields) {
        const auto& members = shader.offsets.at(type);
        if (members.size() != fields.size())
            throw std::runtime_error(std::string("Unexpected field count in ") + type);
        for (const auto& [name, field] : fields) {
            const auto expected = reinterpret_cast<std::uintptr_t>(field) - reinterpret_cast<std::uintptr_t>(base);
            if (members.at(name) != expected)
                throw std::runtime_error(std::string("CPU and SPIR-V disagree on ") + type + "." + name);
        }
    };
    const auto block = [&](const char* type, const char* variable, Interface::Location location, const void* base,
                           std::initializer_list<Field> fields) {
        if (!shader.descriptors.count(variable)) return;
        declared.insert(variable);
        seen.insert(type);
        if (shader.descriptors.at(variable) != location)
            throw std::runtime_error(std::string("Unexpected uniform binding for ") + type);
        record(type, base, fields);
    };
    block("ViewUniforms", "azureView", {0, 0}, &inputs.view,
          {{"cameraPosition", &inputs.view.cameraPosition},
           {"cameraForward", &inputs.view.cameraForward},
           {"cameraRight", &inputs.view.cameraRight},
           {"cameraUp", &inputs.view.cameraUp},
           {"clipViewport", &inputs.view.clipViewport},
           {"worldToClip", &inputs.view.worldToClip}});
    block("LightingUniforms", "azureLighting", {0, 1}, &inputs.lighting,
          {{"clusterGrid", &inputs.lighting.clusterGrid},
           {"clusterLighting", &inputs.lighting.clusterLighting},
           {"mainLightDirection", &inputs.lighting.mainLightDirection},
           {"cascadeSplits", &inputs.lighting.cascadeSplits},
           {"cascadeDepthRanges", &inputs.lighting.cascadeDepthRanges},
           {"cascadeWorldDiameters", &inputs.lighting.cascadeWorldDiameters},
           {"probeCenter", &inputs.lighting.probeCenter},
           {"probeHalfExtents", &inputs.lighting.probeHalfExtents},
           {"probeCapture", &inputs.lighting.probeCapture},
           {"probeParameters", &inputs.lighting.probeParameters},
           {"irradianceOriginSpacing", &inputs.lighting.irradianceOriginSpacing},
           {"irradianceDimensionsEnabled", &inputs.lighting.irradianceDimensionsEnabled},
           {"irradianceParameters", &inputs.lighting.irradianceParameters},
           {"nprDirectionBias", &inputs.lighting.nprDirectionBias},
           {"nprGainFloor", &inputs.lighting.nprGainFloor},
           {"nprAmbientColor", &inputs.lighting.nprAmbientColor},
           {"nprComposition", &inputs.lighting.nprComposition},
           {"nprMainRadiance", &inputs.lighting.nprMainRadiance},
           {"nprLightingParameters", &inputs.lighting.nprLightingParameters}});
    block("FaceSdfUniforms", "azureFace", {2, 0}, &inputs.face,
          {{"faceLightDirection", &inputs.face.faceLightDirection},
           {"faceSdfParameters", &inputs.face.faceSdfParameters},
           {"faceSdfShadowColor", &inputs.face.faceSdfShadowColor}});
    block("PlanarUniforms", "azurePlanar", {2, 1}, &inputs.planar,
          {{"planarEquation", &inputs.planar.equation},
           {"planarX", &inputs.planar.apertureX},
           {"planarY", &inputs.planar.apertureY},
           {"planarSurface", &inputs.planar.surface},
           {"planarFilter", &inputs.planar.filter}});
    block("SkyUniforms", "azureSky", {2, 2}, &inputs.sky,
          {{"skyRight", &inputs.sky.skyRight},
           {"skyUp", &inputs.sky.skyUp},
           {"skyForward", &inputs.sky.skyForward},
           {"skyColor", &inputs.sky.skyColor},
           {"skyParameters", &inputs.sky.skyParameters}});
    block("ReferenceCameraUniforms", "azureReference", {2, 3}, &inputs.referenceCamera,
          {{"referenceColumns", &inputs.referenceCamera.projection.columns},
           {"referenceJitter", &inputs.referenceCamera.projection.jitter},
           {"referenceControl", &inputs.referenceCamera.control},
           {"referenceOffset", &inputs.referenceCamera.offset}});
    block("ReflectionUniforms", "azureReflection", {2, 4}, &inputs.ssr,
          {{"screenReflectionTrace", &inputs.ssr.screenReflectionTrace},
           {"screenReflectionQuality", &inputs.ssr.screenReflectionQuality}});
    block("SurfaceUniforms", "azureSurfaceView", {2, 5}, &inputs.surface,
          {{"renderingParameters", &inputs.surface.renderingParameters},
           {"showcaseParameters", &inputs.surface.showcaseParameters},
           {"qaParameters", &inputs.surface.qaParameters},
           {"unlitGrade", &inputs.surface.unlitGrade},
           {"unlitColorGain", &inputs.surface.unlitColorGain}});
    block("SkyDetailUniforms", "azureSkyDetail", {2, 6}, &inputs.skyDetail, {{"skyDetail", &inputs.skyDetail}});
    block("ObjectRasterUniforms", "azureObjectPages", {2, 7}, &pages, {{"objectShadows", &pages}});
    for (const auto& [name, binding] : shader.descriptors)
        if (!declared.count(name) && (binding.first != 1 || !binding.second))
            throw std::runtime_error("Unexpected material descriptor " + name);
    if (shader.descriptors.count("azureObjectPages")) {
        const auto& page = pages.front();
        AZURE_TEST_CHECK(shader.strides.at("ReferenceObjectShadowRaster") == sizeof(page));
        record("ReferenceObjectShadowRaster", &page,
               {{"columns", &page.raster.projection.columns},
                {"jitter", &page.raster.projection.jitter},
                {"control", &page.raster.control},
                {"offset", &page.raster.offset},
                {"absoluteOrigin", &page.absoluteOrigin}});
    }
    if (shader.descriptors.count("azureSkyDetail")) {
        const auto& detail = inputs.skyDetail;
        record("SkyDetail", &detail,
               {{"layers", &detail.layers}, {"zenith", &detail.zenith}, {"horizon", &detail.horizon},
                {"particles", &detail.particles}, {"effects", &detail.effects}, {"tint", &detail.tint},
                {"cloud", &detail.cloud}, {"highlight", &detail.highlight}, {"highCloud", &detail.highCloud},
                {"haze", &detail.haze}, {"incident", &detail.incident}});
    }
}

void checkScenePrograms(const char* filename) {
    const auto programs = nlohmann::json::parse(readBinaryFile(filename));
    const auto directory = std::filesystem::u8path(programs.at("binaryRoot").get<std::string>());
    const auto read = [&](const std::string& name) {
        return Interface(readBinaryFile((directory / name).u8string()));
    };
    const std::set<std::string> relevant{"background.frag",
                                         "character_depth.frag",
                                         "mesh.frag",
                                         "mesh.vert",
                                         "outline.frag",
                                         "outline.vert",
                                         "outline_mask.frag",
                                         "planar_scene.frag",
                                         "planar_scene.vert",
                                         "reference_scene_depth.frag",
                                         "shadow.frag",
                                         "shadow.vert",
                                         "unlit_blend_early.frag",
                                         "view_fog_surface.frag"};
    const std::set<std::string> options{"AZURE_BINDLESS",        "AZURE_REFERENCE_CAMERA", "AZURE_OBJECT_SHADOW",
                                        "AZURE_OPAQUE_RADIANCE", "AZURE_COMPUTE_SKINNING", "AZURE_SNAPSHOT_DEPTH"};
    std::set<std::string> seen, sources;
    std::set<std::pair<std::string, std::set<std::string>>> variants;
    for (const auto& row : programs.at("programs")) {
        const auto source = row.at("source").get<std::string>();
        if (!relevant.count(source)) continue;
        sources.insert(source);
        std::set<std::string> flags;
        for (const auto& value : row.at("defines")) {
            const auto define = value.get<std::string>();
            const auto key = define.substr(0, define.find('='));
            if (options.count(key)) flags.insert(key);
        }
        if (!variants.emplace(source, flags).second) continue;
        const auto output = row.at("output").get<std::string>();
        try {
            const auto shader = read(output);
            checkBlocks(shader, seen);
            if (source == "shadow.vert") AZURE_TEST_CHECK(shader.descriptors.count("azureObjectPages"));
            if (source == "background.frag") AZURE_TEST_CHECK(shader.descriptors.count("azureSkyDetail"));
            if (source == "mesh.vert" || source == "outline.vert" || source == "mesh.frag") {
                AZURE_TEST_CHECK(shader.descriptors.count("azureView"));
                if (flags.count("AZURE_REFERENCE_CAMERA"))
                    AZURE_TEST_CHECK(shader.descriptors.count("azureReference"));
            }
            const bool surface = source == "mesh.frag" || source == "unlit_blend_early.frag";
            if (surface || source == "shadow.frag") {
                const auto& material = shader.offsets.at("MaterialData");
                AZURE_TEST_CHECK(material.at("alphaCutoff") == 0 && material.at("hairParameters") == 64);
                AZURE_TEST_CHECK(material.at("materialClass") == 112 && material.at("materialPadding") == 124);
                AZURE_TEST_CHECK(material.at("nodeOpacity") == 140);
                AZURE_TEST_CHECK(material.count("textureBase") == flags.count("AZURE_BINDLESS"));
                AZURE_TEST_CHECK(material.count("opaqueRowWidth") == flags.count("AZURE_OPAQUE_RADIANCE"));
                if (material.count("textureBase")) AZURE_TEST_CHECK(material.at("textureBase") == 136);
                if (material.count("opaqueRowWidth")) AZURE_TEST_CHECK(material.at("opaqueRowWidth") == 132);
            }
            if (surface) {
                AZURE_TEST_CHECK(shader.descriptors.count("azureLighting"));
                unsigned id = 14;
                for (auto key : {"sceneLightData", "clusterHeaderData", "clusterIndexData"}) {
                    const Interface::Location expected{1, id++};
                    AZURE_TEST_CHECK(shader.descriptors.at(key) == expected);
                }
                const auto& light = shader.offsets.at("ClusterLight");
                AZURE_TEST_CHECK(light.at("positionRadius") == 0 && light.at("boxRows") == 64);
                AZURE_TEST_CHECK(light.at("boxParameters") == 112 && light.at("characterResponse") == 128);
                AZURE_TEST_CHECK(shader.strides.at("ClusterLight") == 144);
            }
        } catch (const std::exception& error) {
            throw std::runtime_error(output + ": " + error.what());
        }
    }
    AZURE_TEST_CHECK(seen.size() == 10);
    for (const auto* source : {"mesh.frag", "mesh.vert", "shadow.vert", "shadow.frag", "outline.vert",
                               "background.frag", "unlit_blend_early.frag"})
        AZURE_TEST_CHECK(sources.count(source));
    Interface::Names inputs;
    for (const std::string base : {"unlit_blend_early", "character_projected_history"})
        for (const auto* binding : {"", "_bindless"}) {
            const auto current = read(base + binding + ".frag.spv").inputs;
            if (inputs.empty()) inputs = current;
            AZURE_TEST_CHECK(!current.empty() && current == inputs);
        }
    for (const std::string view : {"", "_projected", "_projected_bindless"})
        for (const auto* skin : {"", "_compute"})
            for (const auto* reference : {"", "_reference_camera"})
                AZURE_TEST_CHECK(read("mesh" + view + skin + reference + ".vert.spv").outputs == inputs);
    std::cout << "Checked " << seen.size() << " uniform blocks in " << variants.size() << " program interfaces\n";
}
} // namespace

int main(int argc, char** argv) {
    try {
        if (argc == 2) checkScenePrograms(argv[1]);
        verifyLayout();
        verifyEmissionFrame();
        verifyEnvironmentFrame();
        std::cout << "Scene material layout, authored and frame features, selection and coverage passed\n";
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
