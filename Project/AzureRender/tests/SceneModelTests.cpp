#include "scenes/BlackholeSettings.hpp"
#include "editor/SceneModel.hpp"
#include "runtime/LevelRenderSettings.hpp"

#include <cassert>
#ifdef _MSC_VER
#include <crtdbg.h>
#endif
#include <chrono>
#include <filesystem>
#include <fstream>
#include <cmath>
#include <stdexcept>
#include <string>
#include <iostream>

namespace {
std::string withoutObjectShadows(std::string value) {
    if(const auto line=value.find("viewFog ");line!=std::string::npos)
        value.erase(line,value.find('\n',line)-line+1);
    for(auto line=value.find("objectShadow ");line!=std::string::npos;line=value.find("objectShadow "))
        value.erase(line,value.find('\n',line)-line+1);
    return value;
}
std::string withoutCharacterLightResponse(std::string value) {
    value=withoutObjectShadows(std::move(value));
    const auto line=value.find("lightCharacterResponse ");
    if(line==std::string::npos)throw std::runtime_error("Expected current character light response field");
    value.erase(line,value.find('\n',line)-line+1);return value;
}
std::string withoutLightReceivers(std::string value) {
    value=withoutCharacterLightResponse(std::move(value));
    const auto line=value.find("lightReceivers ");
    if(line==std::string::npos)throw std::runtime_error("Expected current receiver field");
    value.erase(line,value.find('\n',line)-line+1);return value;
}

std::filesystem::path uniquePath(const std::string& suffix) {
    const auto stamp = std::chrono::steady_clock::now()
        .time_since_epoch().count();
    return std::filesystem::temp_directory_path()
        / ("azurerender-scene-" + std::to_string(stamp) + suffix);
}

std::filesystem::path uniqueDirectory() {
    const auto stamp = std::chrono::steady_clock::now()
        .time_since_epoch().count();
    const auto directory = std::filesystem::temp_directory_path()
        / ("azurerender-scene-dir-" + std::to_string(stamp));
    std::filesystem::create_directories(directory);
    return directory;
}

// Counts leftover temporary files (any file whose name contains ".tmp.").
std::size_t countTemporaryFiles(const std::filesystem::path& directory) {
    std::size_t count = 0;
    for (const auto& entry : std::filesystem::directory_iterator(directory)) {
        if (entry.is_regular_file()
            && entry.path().filename().string().find(".tmp.") != std::string::npos) {
            ++count;
        }
    }
    return count;
}

bool loadedDocumentMatches(const std::filesystem::path& path,
                           const azurerender::SceneDocument& expected) {
    const auto loaded = azurerender::SceneDocument::load(path);
    if (loaded.sceneId != expected.sceneId) {
        return false;
    }
    if (loaded.resources.size() != expected.resources.size()
        || loaded.nodes.size() != expected.nodes.size()
        || loaded.lights.size() != expected.lights.size()
        || loaded.renderSettings.showcasePreset
            != expected.renderSettings.showcasePreset
        || loaded.renderSettings.shadow.maximumFilterRadiusTexels
            != expected.renderSettings.shadow.maximumFilterRadiusTexels) {
        return false;
    }
    for (std::size_t index = 0; index < expected.lights.size(); ++index) {
        const azurerender::SceneLight& loadedLight = loaded.lights[index];
        const azurerender::SceneLight& expectedLight = expected.lights[index];
        if (loadedLight.id != expectedLight.id
            || loadedLight.nodeId != expectedLight.nodeId
            || loadedLight.color != expectedLight.color
            || loadedLight.intensity != expectedLight.intensity
            || loadedLight.radius != expectedLight.radius
            || loadedLight.shape.type != expectedLight.shape.type
            || loadedLight.shape.direction != expectedLight.shape.direction
            || loadedLight.shape.innerCone != expectedLight.shape.innerCone
            || loadedLight.shape.outerCone != expectedLight.shape.outerCone
            || loadedLight.shape.falloff != expectedLight.shape.falloff
            || loadedLight.shape.specularScale != expectedLight.shape.specularScale
            || loadedLight.shape.receivers.surfaces != expectedLight.shape.receivers.surfaces
            || loadedLight.shape.receivers.characters != expectedLight.shape.receivers.characters
            || loadedLight.shape.falloffExponent != expectedLight.shape.falloffExponent
            || loadedLight.shape.influenceBox.enabled != expectedLight.shape.influenceBox.enabled
            || loadedLight.shape.influenceBox.worldToBox != expectedLight.shape.influenceBox.worldToBox
            || loadedLight.shape.influenceBox.falloffThreshold != expectedLight.shape.influenceBox.falloffThreshold
            || loadedLight.enabled != expectedLight.enabled) {
            return false;
        }
    }
    return true;
}

}  // namespace

int main() {
#ifdef _MSC_VER
    _CrtSetReportMode(_CRT_ASSERT,_CRTDBG_MODE_FILE);
    _CrtSetReportFile(_CRT_ASSERT,_CRTDBG_FILE_STDERR);
#endif
    {
        using namespace azurerender;
        RenderSettings value;
        const auto defaults = encodeLevelRenderSettings(value);
        assert(defaults.at("schemaVersion") == 20);
        decodeLevelRenderSettings(value, nlohmann::json::object());
        assert(encodeLevelRenderSettings(value) == defaults);
        decodeLevelRenderSettings(value, {{"schemaVersion",7}});
        assert(encodeLevelRenderSettings(value) == defaults);
        decodeLevelRenderSettings(value, {{"schemaVersion",20},{"skyMode",2},{"skyColor",{.125,.25,.5}},
                                           {"skyIntensity",32},{"skyRotation",-360},{"exposure",8}});
        const auto saved = encodeLevelRenderSettings(value);
        RenderSettings reopened;
        decodeLevelRenderSettings(reopened, saved);
        assert(encodeLevelRenderSettings(reopened) == saved);
        bool rejected = false;
        try { decodeLevelRenderSettings(reopened, {{"schemaVersion",20},{"skyMode",1.5},{"exposure",0}}); }
        catch (const std::exception&) { rejected = true; }
        assert(rejected && encodeLevelRenderSettings(reopened) == saved);
    }
    // The data-driven look catalog rejects incompatible schemas before any
    // renderer state is changed.
    {
        const auto invalidCatalog = uniquePath("-looks.json");
        {
            std::ofstream output(invalidCatalog);
            output << R"({"schemaVersion":999,"looks":[]})";
        }
        bool rejected = false;
        try {
            azurerender::loadShowcasePresetCatalog(invalidCatalog);
        } catch (const std::runtime_error&) {
            rejected = true;
        }
        assert(rejected);
        std::filesystem::remove(invalidCatalog);
    }
    azurerender::loadShowcasePresetCatalog(
        std::filesystem::path(AZURERENDER_TEST_SOURCE_DIR)
        / "assets_public/showcase_looks.json");
    // Showcase presets are stable names and complete visual configurations.
    {
        azurerender::RenderSettings settings;
        azurerender::applyShowcasePresetLook(settings, 1);
        static_assert(azurerender::kShowcasePresetVersion == 1);
        assert(azurerender::showcasePresetName(1) == "Endfield Industrial");
        assert(settings.showcasePreset == 1);
        assert(std::abs(settings.grade.exposureEv) < 0.0001F);
        assert(std::abs(settings.grade.saturation - 0.98F) < 0.0001F);
        assert(std::abs(settings.grade.contrast - 1.0F) < 0.0001F);
        assert(std::abs(settings.bloom.strength - 0.10F) < 0.0001F);
        assert(std::abs(settings.outline.strength - 0.22F) < 0.0001F);
        azurerender::validateRenderSettings(settings);
    }

    // 1. A normal save produces a loadable file and leaves no temporary file.
    {
        const auto directory = uniqueDirectory();
        const auto scenePath = directory / "scene.azscene";
        auto document = azurerender::SceneDocument::fromAsset("hero.glb");
        document.sceneId = "atomic-save-test";
        document.reflectionProbe.texture="room.azenv";
        document.reflectionProbe.halfExtents={5,3,4};
        document.reflectionProbe.blendDistance=.5F;
        auto probePayload=nlohmann::json(document.reflectionProbe);
        probePayload["version"]=2;
        probePayload["center"]={3,4,5};
        probePayload["capturePosition"]={1,2,3};
        probePayload["projectionOrigin"]={3,4,5};
        document.reflectionProbe=probePayload.get<azurerender::ReflectionProbe>();
        document.viewFog.enabled=true;document.viewFog.asset="view.azfog";
        document.viewFog.captureView=azurerender::CameraViewDescriptor{};
        document.viewFog.projection.extent={2560,1440};
        document.irradianceVolume.asset="field.aziv";
        document.irradianceVolume.intensity=.75F;
        document.irradianceVolume.enabled=true;
        document.irradianceVolume.sampling={.25F,.2F,49.875F};
        document.renderSettings.sceneLightingEnabled = true;
        document.lights.push_back({
            "key-light", "root", {1.0F, 0.5F, 0.25F}, 2.0F, 5.0F, true});
        document.lights[0].shape.type = azurerender::LightKind::Spot;
        document.lights[0].shape.innerCone = .25F;
        document.lights[0].shape.outerCone = .5F;
        document.lights[0].shape.falloff=azurerender::LightFalloff::RangePower;
        document.lights[0].shape.falloffExponent=3.5F;
        document.lights[0].shape.specularScale=.195F;
        document.lights[0].shape.receivers.characters=false;
        document.lights[0].shape.influenceBox.enabled=true;
        document.lights[0].shape.influenceBox.worldToBox[0]={0,.5F,0,-.5F};
        document.lights[0].shape.influenceBox.worldToBox[1]={-1,0,0,0};
        document.save(scenePath);
        auto analyticDocument=document;analyticDocument.viewFog.asset.clear();analyticDocument.viewFog.captureView.reset();
        analyticDocument.viewFog.analytic=azurerender::AnalyticFogSettings{};
        analyticDocument.viewFog.analytic->aerial=azurerender::ExponentialAerialFog{};
        analyticDocument.viewFog.analytic->aerial->density=.1F;
        analyticDocument.save(directory/"analytic-fog.azscene");
        const auto analyticReloaded=azurerender::SceneDocument::load(directory/"analytic-fog.azscene");
        assert(analyticReloaded.viewFog.asset.empty()&&analyticReloaded.viewFog.analytic);
        assert(analyticReloaded.viewFog.analytic->aerial->density==.1F);

        auto queryDocument=document;
        queryDocument.irradianceVolume.sampling.pixelOrigin=azurerender::IrradianceQueryParameters::PixelOrigin::BottomLeft;
        queryDocument.irradianceVolume.sampling.jitterSpace=azurerender::IrradianceQueryParameters::JitterSpace::Field;
        queryDocument.save(directory/"query-frame.azscene");
        const auto queryReloaded=azurerender::SceneDocument::load(directory/"query-frame.azscene");
        assert(queryReloaded.irradianceVolume.sampling.pixelOrigin==azurerender::IrradianceQueryParameters::PixelOrigin::BottomLeft);
        assert(queryReloaded.irradianceVolume.sampling.jitterSpace==azurerender::IrradianceQueryParameters::JitterSpace::Field);
        auto fieldDocument=document;fieldDocument.reflectionProbe.field=azurerender::ReflectionProbeField{};
        azurerender::ReflectionProbeVolume volume;volume.arrayLayer=2;volume.fade=.5F;fieldDocument.reflectionProbe.field->probes={volume};
        fieldDocument.reflectionProbe.field->worldToField[0][0]=-1;
        fieldDocument.save(directory/"probe-field.azscene");
        const auto fieldReloaded=azurerender::SceneDocument::load(directory/"probe-field.azscene");
        assert(fieldReloaded.reflectionProbe.field&&fieldReloaded.reflectionProbe.field->probes[0].arrayLayer==2);
        assert(fieldReloaded.reflectionProbe.field->worldToField[0][0]==-1);
        const auto shapeReloaded=azurerender::SceneDocument::load(scenePath).lights[0].shape;
        auto responseDocument=document;
        responseDocument.lights[0].shape.characterResponse={true,.25F,.8F};
        responseDocument.save(directory/"character-response.azscene");
        const auto localResponse=azurerender::SceneDocument::load(directory/"character-response.azscene").lights[0].shape.characterResponse;
        if(!localResponse.present||localResponse.diffuseFloor!=.25F||localResponse.compression!=.8F) {
            std::cerr<<"Scene documents must save and reopen the public character light response\n";return 1;
        }
        auto lineDocument=responseDocument;auto& lineShape=lineDocument.lights[0].shape;
        lineShape.type=azurerender::LightKind::Point;lineShape.falloff=azurerender::LightFalloff::SmoothInverseSquare;
        lineShape.characterResponse.schemaVersion=2;lineShape.characterResponse.linearLength=1;
        lineDocument.save(directory/"line-response.azscene");
        const auto lineResponse=azurerender::SceneDocument::load(directory/"line-response.azscene").lights[0].shape.characterResponse;
        if(lineResponse.schemaVersion!=2||lineResponse.linearLength!=1) {
            std::cerr<<"Scene documents must retain version two line-response fields\n";return 1;
        }
        assert(shapeReloaded.specularScale==.195F);
        auto blendDocument=responseDocument;auto& blendShape=blendDocument.lights[0].shape;
        blendShape.type=azurerender::LightKind::Spot;blendShape.falloff=azurerender::LightFalloff::RangePower;
        blendShape.characterResponse={};auto& blendResponse=blendShape.characterResponse;
        blendResponse.present=true;blendResponse.schemaVersion=3;blendResponse.strength=.7F;
        blendResponse.facingWeight=.25F;blendResponse.projectedDistance=true;blendResponse.order=8;
        blendDocument.save(directory/"blend-response.azscene");
        const auto blendReloaded=azurerender::SceneDocument::load(directory/"blend-response.azscene").lights[0].shape.characterResponse;
        if(!blendReloaded.isProjectedColorBlend()||blendReloaded.strength!=.7F||blendReloaded.facingWeight!=.25F||blendReloaded.order!=8)
            throw std::runtime_error("Scene save and reopen must preserve ordered color composition");
        assert(shapeReloaded.falloff==azurerender::LightFalloff::RangePower&&shapeReloaded.falloffExponent==3.5F);
        auto rimDocument=blendDocument;auto& rimResponse=rimDocument.lights[0].shape.characterResponse;
        rimResponse={};rimResponse.present=true;rimResponse.schemaVersion=4;
        rimResponse.specialMode=azurerender::LightShape::CharacterResponse::SpecialMode::ScreenRim;
        rimResponse.rimOffsetScale=.4F;rimResponse.rimSurfaceTint=.8F;
        rimDocument.save(directory/"screen-rim.azscene");
        const auto rimReloaded=azurerender::SceneDocument::load(directory/"screen-rim.azscene").lights[0].shape.characterResponse;
        if(!rimReloaded.isCharacterOnly()||rimReloaded.rimOffsetScale!=.4F||rimReloaded.rimSurfaceTint!=.8F)
            throw std::runtime_error("Scene save and reopen must retain special character light parameters");
        assert(shapeReloaded.influenceBox.enabled&&shapeReloaded.influenceBox.worldToBox==document.lights[0].shape.influenceBox.worldToBox);
        if(shapeReloaded.receivers.characters||!shapeReloaded.receivers.surfaces) {
            std::cerr<<"Scene save and reopen must preserve light receiver selection\n";return 1;
        }
        auto directionalDocument=document;
        directionalDocument.lights[0].shape.type=azurerender::LightKind::Directional;
        directionalDocument.save(directory/"directional.azscene");
        assert(azurerender::SceneDocument::load(directory/"directional.azscene").lights[0].shape.type==azurerender::LightKind::Directional);
        const auto probeReloaded=azurerender::SceneDocument::load(scenePath).reflectionProbe;
        assert(probeReloaded.texture=="room.azenv" && probeReloaded.halfExtents==document.reflectionProbe.halfExtents);
        assert(probeReloaded.blendDistance==.5F);
        assert((probeReloaded.project({3,4,5},{1,0,0})==std::array<float,3>{5,0,0}));
        auto defaultOriginDocument=document;
        probePayload.erase("projectionOrigin");probePayload["version"]=1;
        defaultOriginDocument.reflectionProbe=probePayload.get<azurerender::ReflectionProbe>();
        defaultOriginDocument.save(directory/"capture-origin.azscene");
        auto defaultProbe=azurerender::SceneDocument::load(directory/"capture-origin.azscene").reflectionProbe;
        assert((defaultProbe.project({3,4,5},{1,0,0})==std::array<float,3>{7,2,2}));
        defaultProbe.capturePosition={2,3,4};
        assert((defaultProbe.project({3,4,5},{1,0,0})==std::array<float,3>{6,1,1}));
        const auto giReloaded=azurerender::SceneDocument::load(scenePath).irradianceVolume;
        const auto fogReloaded=azurerender::SceneDocument::load(scenePath).viewFog;
        if(!fogReloaded.enabled||fogReloaded.asset!=document.viewFog.asset||fogReloaded.projection.extent!=document.viewFog.projection.extent)
            throw std::runtime_error("Scene save and reopen must retain view fog binding");
        {
            std::ifstream file(scenePath);
            std::string legacy((std::istreambuf_iterator<char>(file)),std::istreambuf_iterator<char>());
            const auto line=legacy.find("viewFog ");
            legacy.erase(line,legacy.find('\n',line)-line+1);
            const auto header=legacy.find("schemaVersion 14");legacy.replace(header,16,"schemaVersion 13");
            const auto path=directory/"version-thirteen.azscene";{std::ofstream out(path);out<<legacy;}
            if(azurerender::SceneDocument::load(path).viewFog.enabled)
                throw std::runtime_error("Version thirteen must retain disabled fog default");
        }
        assert(giReloaded.asset=="field.aziv" && giReloaded.enabled && giReloaded.intensity==.75F);
        assert(giReloaded.sampling.normalOffset==.25F && giReloaded.sampling.jitterAmplitude==.2F && giReloaded.sampling.phase==49.875F);
        auto invalidGi=nlohmann::json(document.irradianceVolume);invalidGi["version"]=999;
        bool rejectedGi=false;
        try{(void)invalidGi.get<azurerender::IrradianceVolumeBinding>();}catch(const std::invalid_argument&){rejectedGi=true;}
        assert(rejectedGi);
        {
            std::ifstream saved(scenePath);
            const std::string contents(
                (std::istreambuf_iterator<char>(saved)),
                std::istreambuf_iterator<char>());
            assert(contents.find("renderSettingsVersion "+std::to_string(azurerender::RenderSettings::kSchemaVersion))
                != std::string::npos);
            assert(contents.find("schemaVersion "+std::to_string(azurerender::SceneDocument::kSchemaVersion)) != std::string::npos);
            assert(contents.find("lightCount 1") != std::string::npos);
            assert(contents.find("shadowMaximumFilterRadiusTexels 8")
                != std::string::npos);
            auto legacy=withoutLightReceivers(contents);
            const auto responseLine=legacy.find("lightSpecularScale ");assert(responseLine!=std::string::npos);
            legacy.erase(responseLine,legacy.find('\n',responseLine)-responseLine+1);
            const auto header=legacy.find("schemaVersion 14");assert(header!=std::string::npos);
            legacy.replace(header,16,"schemaVersion 6");
            const auto falloffLine=legacy.find("lightFalloff ");assert(falloffLine!=std::string::npos);
            legacy.erase(falloffLine,legacy.find('\n',falloffLine)-falloffLine+1);
            const auto boxLine=legacy.find("lightInfluenceBox ");assert(boxLine!=std::string::npos);
            legacy.erase(boxLine,legacy.find('\n',boxLine)-boxLine+1);
            const auto giLine=legacy.find("irradianceVolume ");assert(giLine!=std::string::npos);
            legacy.erase(giLine,legacy.find('\n',giLine)-giLine+1);
            const auto legacyPath=directory/"legacy.azscene";
            {std::ofstream legacyFile(legacyPath);legacyFile<<legacy;}
            assert(!azurerender::SceneDocument::load(legacyPath).irradianceVolume.enabled);
            assert(!azurerender::SceneDocument::load(legacyPath).lights[0].shape.influenceBox.enabled);
            assert(azurerender::SceneDocument::load(legacyPath).lights[0].shape.falloff==azurerender::LightFalloff::Legacy);
        }
        {
            std::ifstream saved(scenePath);
            std::string versionEight((std::istreambuf_iterator<char>(saved)),std::istreambuf_iterator<char>());
            versionEight=withoutLightReceivers(versionEight);
            const auto responseLine=versionEight.find("lightSpecularScale ");assert(responseLine!=std::string::npos);
            versionEight.erase(responseLine,versionEight.find('\n',responseLine)-responseLine+1);
            const auto header=versionEight.find("schemaVersion 14");assert(header!=std::string::npos);
            versionEight.replace(header,16,"schemaVersion 8");
            const auto boxLine=versionEight.find("lightInfluenceBox ");assert(boxLine!=std::string::npos);
            versionEight.erase(boxLine,versionEight.find('\n',boxLine)-boxLine+1);
            const auto path=directory/"version-eight.azscene";
            {std::ofstream file(path);file<<versionEight;}
            const auto reopened=azurerender::SceneDocument::load(path).lights[0].shape;
            assert(!reopened.influenceBox.enabled&&reopened.falloff==azurerender::LightFalloff::RangePower&&reopened.falloffExponent==3.5F);
        }
        {
            std::ifstream saved(scenePath);
            std::string versionNine((std::istreambuf_iterator<char>(saved)),std::istreambuf_iterator<char>());
            versionNine=withoutLightReceivers(versionNine);
            const auto line=versionNine.find("lightSpecularScale ");assert(line!=std::string::npos);
            versionNine.erase(line,versionNine.find('\n',line)-line+1);
            const auto header=versionNine.find("schemaVersion 14");assert(header!=std::string::npos);
            versionNine.replace(header,16,"schemaVersion 9");
            const auto path=directory/"version-nine.azscene";
            {std::ofstream file(path);file<<versionNine;}
            const auto shape=azurerender::SceneDocument::load(path).lights[0].shape;
            assert(shape.specularScale==1.F&&shape.influenceBox.enabled);
        }
        {
            std::ifstream saved(scenePath);
            std::string legacy((std::istreambuf_iterator<char>(saved)),std::istreambuf_iterator<char>());
            legacy=withoutLightReceivers(legacy);
            const auto header=legacy.find("schemaVersion 14");
            legacy.replace(header,16,"schemaVersion 10");
            const auto path=directory/"version-ten.azscene";
            {std::ofstream file(path);file<<legacy;}
            const auto receivers=azurerender::SceneDocument::load(path).lights[0].shape.receivers;
            if(!receivers.surfaces||!receivers.characters) {
                std::cerr<<"Version ten must default to all light receivers\n";return 1;
            }
        }
        assert(std::filesystem::exists(scenePath));
        {
            std::ifstream file(scenePath);
            auto legacy=withoutCharacterLightResponse(std::string((std::istreambuf_iterator<char>(file)),std::istreambuf_iterator<char>()));
            const auto header=legacy.find("schemaVersion 14");legacy.replace(header,16,"schemaVersion 11");
            const auto path=directory/"version-eleven.azscene";{std::ofstream out(path);out<<legacy;}
            if(azurerender::SceneDocument::load(path).lights[0].shape.characterResponse.present) {
                std::cerr<<"Version eleven must retain the default character response\n";return 1;
            }
        }
        assert(loadedDocumentMatches(scenePath, document));
        assert(azurerender::SceneDocument::load(scenePath).renderSettings.sceneLightingEnabled);
        assert(countTemporaryFiles(directory) == 0);
        std::filesystem::remove_all(directory);
    }

    // 1b. A multi-resource scene round-trips resources, nodes and their
    //     transforms exactly.
    {
        const auto directory = uniqueDirectory();
        const auto scenePath = directory / "multi.azscene";
        azurerender::SceneDocument document;
        document.sceneId = "multi-resource-test";
        document.resources.push_back({"asset-0", "gltf", "hero.glb"});
        document.resources.push_back({"prop-1", "gltf", "prop.glb"});
        azurerender::SceneNode root;
        root.id = "root";
        root.name = "hero";
        root.resourceId = "asset-0";
        document.nodes.push_back(root);
        azurerender::SceneNode prop;
        prop.id = "prop";
        prop.name = "prop";
        prop.parentId = "root";
        prop.resourceId = "prop-1";
        prop.translation = {2.0F, 0.5F, -1.0F};
        prop.rotation = {0.0F, 45.0F, 0.0F};
        prop.scale = {0.5F, 0.5F, 0.5F};
        prop.visible = false;
        document.nodes.push_back(prop);
        document.save(scenePath);

        const auto loaded = azurerender::SceneDocument::load(scenePath);
        assert(loaded.resources.size() == 2);
        assert(loaded.resources[1].id == "prop-1");
        assert(loaded.resources[1].path == "prop.glb");
        assert(loaded.nodes.size() == 2);
        const azurerender::SceneNode& loadedProp = loaded.nodes[1];
        assert(loadedProp.parentId == "root");
        assert(loadedProp.resourceId == "prop-1");
        assert(std::abs(loadedProp.translation[0] - 2.0F) < 0.0001F);
        assert(std::abs(loadedProp.rotation[1] - 45.0F) < 0.0001F);
        assert(std::abs(loadedProp.scale[0] - 0.5F) < 0.0001F);
        assert(!loadedProp.visible);
        std::filesystem::remove_all(directory);
    }

    // 8. Settings migration rejects future schemas and defaults legacy
    //    renderer selection without weakening current validation.
    {
        azurerender::RenderSettings settings;
        settings.sceneType = azurerender::SceneType::Blackhole;
        const auto migrated = azurerender::migrateRenderSettings(settings, 3);
        assert(migrated.sceneType == azurerender::SceneType::Character);
        bool rejected = false;
        try {
            (void)azurerender::migrateRenderSettings(
                settings, azurerender::RenderSettings::kSchemaVersion + 1);
        } catch (const std::invalid_argument&) {
            rejected = true;
        }
        assert(rejected);
    }

    // 9. Quality profiles are stable and temporal history resets exactly when
    //    a sampling or camera contract changes.
    {
        const auto cinematic = azurerender::blackholeQualityParameters(
            azurerender::BlackholeQuality::Cinematic);
        assert(cinematic.maxTraceSteps == 1800);
        assert(cinematic.samplesPerPixel == 4);
        azurerender::BlackholeSettings previous;
        azurerender::BlackholeSettings current = previous;
        assert(!azurerender::blackholeHistoryNeedsReset(previous, current));
        current.camera = azurerender::BlackholeCamera::OverShoulder;
        assert(azurerender::blackholeHistoryNeedsReset(previous, current));
        current = previous;
        current.quality = azurerender::BlackholeQuality::Balanced;
        assert(azurerender::blackholeHistoryNeedsReset(previous, current));
    }

    // 2. Re-saving over an existing file replaces it atomically and cleanly.
    {
        const auto directory = uniqueDirectory();
        const auto scenePath = directory / "overwrite.azscene";
        auto first = azurerender::SceneDocument::fromAsset("hero.glb");
        first.sceneId = "first";
        first.save(scenePath);
        auto second = azurerender::SceneDocument::fromAsset("mecha.glb");
        second.sceneId = "second";
        second.save(scenePath);
        assert(loadedDocumentMatches(scenePath, second));
        assert(countTemporaryFiles(directory) == 0);
        std::filesystem::remove_all(directory);
    }

    // 3. A failed save to an unwritable directory keeps any pre-existing
    //    target intact and leaves no temporary file behind.
    {
        const auto directory = uniqueDirectory();
        const auto scenePath = directory / "kept.azscene";
        auto document = azurerender::SceneDocument::fromAsset("hero.glb");
        document.sceneId = "kept";
        document.save(scenePath);
        const auto original = std::filesystem::file_size(scenePath);

        // A path whose parent is a regular file is never a writable directory.
        const auto blocker = directory / "not-a-directory";
        {
            std::ofstream blockerStream(blocker);
            blockerStream << "occupied";
        }
        const auto blockedPath = blocker / "scene.azscene";
        bool threw = false;
        try {
            document.save(blockedPath);
        } catch (const std::runtime_error&) {
            threw = true;
        }
        assert(threw);
        // The pre-existing target is untouched and no temporary file remains.
        assert(std::filesystem::exists(scenePath));
        assert(std::filesystem::file_size(scenePath) == original);
        assert(countTemporaryFiles(directory) == 0);
        std::filesystem::remove_all(directory);
    }

    // 4. A save into a missing parent directory fails without side effects.
    {
        const auto directory = uniqueDirectory();
        const auto scenePath = directory / "missing" / "scene.azscene";
        auto document = azurerender::SceneDocument::fromAsset("hero.glb");
        bool threw = false;
        try {
            document.save(scenePath);
        } catch (const std::runtime_error&) {
            threw = true;
        }
        assert(threw);
        assert(!std::filesystem::exists(scenePath));
        assert(countTemporaryFiles(directory) == 0);
        std::filesystem::remove_all(directory);
    }

    // 5. Save-then-load round trip preserves settings beyond the first fields.
    {
        const auto directory = uniqueDirectory();
        const auto scenePath = directory / "settings.azscene";
        auto document = azurerender::SceneDocument::fromAsset("hero.glb");
        document.renderSettings.styleMaskStrength = 0.55f;
        document.renderSettings.innerOutlineEnabled = false;
        document.save(scenePath);
        const auto loaded = azurerender::SceneDocument::load(scenePath);
        assert(loaded.renderSettings.styleMaskStrength
            == document.renderSettings.styleMaskStrength);
        assert(loaded.renderSettings.innerOutlineEnabled
            == document.renderSettings.innerOutlineEnabled);
        assert(countTemporaryFiles(directory) == 0);
        std::filesystem::remove_all(directory);
    }

    // 6. Scene renderer selector survives a save-then-load round trip.
    {
        const auto directory = uniqueDirectory();
        const auto scenePath = directory / "renderer.azscene";
        auto document = azurerender::SceneDocument::fromAsset("hero.glb");
        document.renderSettings.sceneType =
            azurerender::SceneType::Blackhole;
        azurerender::setBlackholeSettings(document.renderSettings.sceneSettings,
            {azurerender::BlackholeQuality::Balanced, azurerender::BlackholeCamera::OverShoulder});
        document.renderSettings.characterPresentation.backgroundEnabled = false;
        document.renderSettings.characterPresentation.platformEnabled = false;
        azurerender::SceneNode instance;
        instance.id = "hero-instance";
        instance.name = "Hero Instance";
        instance.parentId = "root";
        instance.resourceId = "asset-0";
        instance.translation = {1.0F, 2.0F, 3.0F};
        instance.rotation = {0.0F, 45.0F, 0.0F};
        instance.scale = {0.5F, 0.5F, 0.5F};
        instance.prefabSource = "prefabs/hero.azprefab";
        instance.instanceOf = "hero-template";
        document.nodes.push_back(instance);
        document.save(scenePath);
        const auto loaded = azurerender::SceneDocument::load(scenePath);
        assert(loaded.renderSettings.sceneType
            == azurerender::SceneType::Blackhole);
        assert(azurerender::blackholeSettings(loaded.renderSettings.sceneSettings).quality
            == azurerender::BlackholeQuality::Balanced);
        assert(azurerender::blackholeSettings(loaded.renderSettings.sceneSettings).camera
            == azurerender::BlackholeCamera::OverShoulder);
        {
            std::ifstream saved(scenePath);
            std::string text((std::istreambuf_iterator<char>(saved)), std::istreambuf_iterator<char>());
            saved.close();
            const std::string fields = "blackholeQuality balanced\nblackholeCamera over-shoulder\n";
            const auto position = text.find(fields);
            assert(position != std::string::npos);
            auto malformed = text;
            malformed.replace(position, fields.size(), "blackholeCamera unsupported\n");
            std::ofstream(scenePath) << malformed;
            bool rejected = false;
            try { (void)azurerender::SceneDocument::load(scenePath); }
            catch (const std::runtime_error&) { rejected = true; }
            assert(rejected);
            text.erase(position, fields.size());
            std::ofstream(scenePath) << text;
            const auto absent = azurerender::SceneDocument::load(scenePath);
            const auto defaults = azurerender::blackholeSettings(absent.renderSettings.sceneSettings);
            assert(defaults.quality == azurerender::BlackholeQuality::Cinematic);
            assert(defaults.camera == azurerender::BlackholeCamera::Front);
        }
        assert(!loaded.renderSettings.characterPresentation.backgroundEnabled);
        assert(!loaded.renderSettings.characterPresentation.platformEnabled);
        assert(loaded.nodes.size() == 2);
        assert(loaded.nodes[1].translation == instance.translation);
        assert(loaded.nodes[1].prefabSource == instance.prefabSource);
        assert(loaded.nodes[1].instanceOf == instance.instanceOf);
        assert(countTemporaryFiles(directory) == 0);
        std::filesystem::remove_all(directory);
    }

    // 7. Schema v1 documents without a sceneRenderer field default to
    //    Character instead of failing.
    {
        const auto directory = uniqueDirectory();
        const auto scenePath = directory / "legacy.azscene";
        {
            std::ofstream legacy(scenePath);
            legacy << "AzureRender Scene v1\n"
                   << "schemaVersion 1\n"
                   << "sceneId \"legacy\"\n"
                   << "resourceCount 1\n"
                   << "resource \"asset-0\" \"gltf\" \"hero.glb\"\n"
                   << "nodeCount 1\n"
                   << "node \"root\" \"legacy\" \"\" \"asset-0\"\n"
                   << "visible true\n"
                   << "showcasePreset 0\n"
                   << "styleMaskStrength 1\n"
                   << "diffuseBandThreshold 0.4\n"
                   << "innerOutlineEnabled true\n"
                   << "outlineStrength 0.4\n"
                   << "gradeExposureEv 0\n";
        }
        const auto loaded = azurerender::SceneDocument::load(scenePath);
        assert(loaded.renderSettings.sceneType
            == azurerender::SceneType::Character);
        assert(loaded.lights.empty());
        assert(countTemporaryFiles(directory) == 0);
        std::filesystem::remove_all(directory);
    }

    {
        const auto directory = uniqueDirectory();
        const auto scenePath = directory / "legacy-v2.azscene";
        {
            std::ofstream legacy(scenePath);
            legacy << "AzureRender Scene v1\n"
                   << "schemaVersion 2\n"
                   << "renderSettingsVersion 7\n"
                   << "sceneId \"legacy-v2\"\n"
                   << "resourceCount 0\n"
                   << "nodeCount 0\n"
                   << "showcasePreset 0\n"
                   << "styleMaskStrength 1\n"
                   << "diffuseBandThreshold 0.4\n"
                   << "shadowMaximumFilterRadiusTexels 8\n"
                   << "innerOutlineEnabled true\n"
                   << "outlineStrength 0.4\n"
                   << "gradeExposureEv 0\n"
                   << "characterBackgroundEnabled true\n"
                   << "characterPlatformEnabled true\n"
                   << "blackholeQuality cinematic\n"
                   << "blackholeCamera front\n"
                   << "sceneRenderer character\n";
        }
        const auto loaded = azurerender::SceneDocument::load(scenePath);
        assert(loaded.sceneId == "legacy-v2");
        assert(loaded.lights.empty());
        std::filesystem::remove_all(directory);
    }

    return 0;
}
