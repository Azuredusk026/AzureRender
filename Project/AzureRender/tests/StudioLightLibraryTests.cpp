#include "editor/EditorRenderResourceState.hpp"
#include "editor/EditorSession.hpp"
#include "editor/commands/EditService.hpp"
#include "render/EnvironmentAsset.hpp"
#include "runtime/LevelRenderSettings.hpp"
#include "runtime/StudioLightLibrary.hpp"
#include "resources/ResourceLocator.hpp"
#ifdef AZURERENDER_HAS_IMGUI
#include "editor/environment/StudioLightPreview.hpp"
#endif
#include <algorithm>
#include <chrono>
#include <iostream>
#include <set>

using namespace azurerender;

namespace {
void check(bool ok, const char* message) { if (!ok) throw std::runtime_error(message); }

void checkLibrary() {
    const auto& library = StudioLightLibrary::installed();
    std::set<std::string> categories, ids;
    for (const auto& entry : library.entries()) {
        WorldEnvironment world;
        world.studioLight = entry.id;
        library.resolve(world);
        check(ids.insert(entry.id).second && world.radiance && !entry.title.empty(), "Invalid light identity");
        check(std::filesystem::is_regular_file(entry.previewPath), "Missing HDRI preview");
        const auto preview = loadEnvironmentImage({entry.previewPath.u8string()});
        check(preview.width == preview.height*2 && preview.width >= 512, "Invalid equirectangular preview");
        const auto full = loadEnvironmentImage({world.radiance->path});
        check(full.width == entry.width && full.width == 2*full.height &&
              full.rgba16f.size() == std::size_t(full.width)*full.height*4, "Panorama is not full resolution");
        check(world.radiance->diffuse[0][1] > 0.F, "No ambient signal");
        categories.insert(entry.group);
    }
    for (const auto* category : {"studio","architecture","interior","nature","sky","reference"})
        check(categories.count(category) != 0, "Missing light condition");
    check(library.require("evening_007b_ldr").radiance->fingerprint ==
          "7a50dfb01ff8e12b4b3dfbcbae4ef698ee46f05ee468a691d80c11446bf3aeba", "Legacy reference changed");
    check(library.require("evening_007b").radiance->fingerprint !=
          library.require("evening_007b_ldr").radiance->fingerprint,"HDR and LDR must be distinct");
    WorldDiffuse sh{};
    sh[0] = {1.F,.5F,.2F};
    sh[1] = {.3F,0.F,.4F};
    const auto east = worldDiffuse(sh,1,0,0), west = worldDiffuse(sh,-1,0,0);
    check(east[0] > west[0] && east[1] == west[1] && west[2] == 0, "Directional diffuse projection");
}

void checkSettings(const std::filesystem::path& path) {
    auto document = SceneDocument::fromAsset("test.gltf");
    auto context = std::make_shared<EditorContext>(document,path);
    EditorSession session(context);
    EditorRenderResourceState resident;
    resident.load(document, []{});
    const auto before = context->documentContent();
    const auto edit = [&](nlohmann::json data) {
        return session.edit("render.settings",{{"values",{{"skyMode",1},{"worldEnvironment",data}}}});
    };
    const auto patch = [](const std::string& asset) { return nlohmann::json{{"schemaVersion",1},{"studioLight",asset}}; };
    for (const auto& invalid : {patch("missing"),patch("../world"),patch("D:/test.exr"),
                               nlohmann::json{{"schemaVersion",0}},nlohmann::json{{"schemaVersion",1},{"unknown",2}},
                               nlohmann::json{{"schemaVersion",1},{"backgroundBlur",1.1F}},
                               nlohmann::json{{"schemaVersion",1},{"backgroundOpacity",-1}},
                               nlohmann::json{{"schemaVersion",1},{"backgroundExposure",9}}}) {
        check(!edit(invalid),"Accepted an invalid light");
        check(context->documentContent()==before && !context->undoCount(),"Failed selection changed document");
    }
    check(bool(edit(patch("pine_attic"))),"Could not apply world");
    check(resident.needsReload(context->scene()),"World selection did not invalidate render resources");
    const auto onlyLight = [&]{
        return resident.onlyStudioLightChanged(context->scene(), context->renderSettings().pipeline);
    };
    check(onlyLight(),"First selection did not isolate the panorama");
    check(!resident.onlyStudioLightChanged(context->scene(), RenderPipelineSelection{"other", {}}),
          "Changed pipeline used the light-only path");
    auto changedMesh = context->scene();
    changedMesh.resources.at(0).path = "other.gltf";
    check(!resident.onlyStudioLightChanged(changedMesh, changedMesh.renderSettings.pipeline),
          "Changed geometry used the light-only path");
    resident.load(context->scene(), []{});
    check(bool(edit({{"schemaVersion",1},{"backgroundExposure",-2.F},{"backgroundBlur",.15F},
                     {"backgroundOpacity",.4F}})),"Background adjustment failed");
    check(bool(session.edit("render.settings",{{"values",{{"skyIntensity",3.F},{"skyRotation",45.F}}}})),
          "Lighting adjustment failed");
    const auto& sky = context->renderSettings().sky;
    check(sky.world.radiance && sky.intensity == 3.F && sky.backgroundGain() == .25F, "Gain leaked to camera");
    check(!resident.needsReload(context->scene()) && !onlyLight(),"A lighting slider rebuilt textures");
    auto serialized = encodeLevelRenderSettings(context->renderSettings());
    check(serialized.dump().find(sky.world.radiance->path)==std::string::npos,"Machine path leaked into project");
    RenderSettings roundtrip;
    decodeLevelRenderSettings(roundtrip, serialized);
    resolveStudioLight(roundtrip.sky.world);
    check(roundtrip.sky.world.radiance == sky.world.radiance && roundtrip.sky.world.backgroundOpacity==.4F,
          "Level lost selected world or opacity");
    context->scene().save(path);
    auto reloaded = SceneDocument::load(path);
    check(reloaded.renderSettings.sky.world.radiance == sky.world.radiance &&
          reloaded.renderSettings.sky.world.backgroundBlur==.15F, "Standalone round trip failed");
    auto visible = context->renderSettings().sky;
    resident.applyResidentSky(visible);
    const auto attic = visible.world.radiance;
    check(bool(edit(patch("forest_slope"))) && resident.needsReload(context->scene()),"Switch failed");
    auto waiting = context->renderSettings().sky;
    waiting.intensity = .1F;
    waiting.rotationDegrees = -45.F;
    waiting.world.backgroundBlur = .9F;
    resident.applyResidentSky(waiting);
    check(waiting.world.radiance == attic && waiting.world.studioLight == "pine_attic" &&
          waiting.intensity == 3.F && waiting.rotationDegrees == 45.F &&
          waiting.world.backgroundBlur == .15F && waiting.backgroundGain() == .25F,
          "Pending panorama lost the last visible light or reverted slider values");
    check(context->renderSettings().sky.world.studioLight == "forest_slope",
          "Frame preparation overwrote the pending selection");
    check(onlyLight(),"A second studio light required a full reload");
    check(bool(session.edits().undo()) && !resident.needsReload(context->scene()),"Undo failed");
    check(bool(session.edits().redo()) && resident.needsReload(context->scene()),"Redo failed");
    check(bool(edit(encodeWorldEnvironment({}))) && !context->renderSettings().sky.world.radiance,"Clear failed");
    check(!onlyLight() && resident.needsReload(context->scene()),"Clear must restore the original sky");
    check(!encodeLevelRenderSettings(context->renderSettings()).contains("worldEnvironment"),"Legacy schema drift");
}
void checkProject(const std::filesystem::path& project) {
    std::filesystem::copy(ResourceLocator{}.publicAsset("gameplay"), project,
                          std::filesystem::copy_options::recursive);
    const auto file = project / "project.azureproject";
    auto context = EditorContext::openProject(file);
    RenderSettings attached = context->renderSettings();
    context->attachRenderSettings(attached);
    EditorSession session(context);
    const auto metadata = session.edits().current("render.environment.describe");
    const auto& properties = metadata.value.at("worldProperties");
    check(properties.size() == 4 && properties.at(0).at("name") == "studioLight" &&
          properties.at(1).at("unit") == "EV" && properties.at(2).at("minimum") == 0 &&
          properties.at(3).at("default") == 1, "World field metadata drift");
    const auto entries = session.edits().current("render.environment.list");
    check(entries.value.size() == StudioLightLibrary::installed().entries().size(), "Catalog command mismatch");
    const nlohmann::json world = {{"schemaVersion",1},{"studioLight","photo_studio_loft_hall"},
                                  {"backgroundBlur",0.F},{"backgroundExposure",-.75F}};
    check(bool(session.edit("render.settings",{{"values",{{"skyMode",1},{"skyIntensity",.6F},
                                                         {"worldEnvironment",world}}}})), "Project world edit");
    check(attached.sky.world.radiance && attached.sky.world.radiance == session.viewScene().renderSettings.sky.world.radiance,
          "Viewport and project have different radiance");
    check(bool(session.edit("document.save")), "Project world save");
    context->detachRenderSettings();
    auto reopened = EditorContext::openProject(file,context->scenePath());
    const auto& sky = reopened->renderSettings().sky;
    check(sky.world.radiance && sky.world.studioLight == "photo_studio_loft_hall" &&
          sky.world.backgroundExposure == -.75F && sky.intensity == .6F &&
          context->documentContent() == reopened->documentContent(), "Project world round trip");
}

#ifdef AZURERENDER_HAS_IMGUI
void checkPreview() {
    const auto& library = StudioLightLibrary::installed();
    StudioLightPreview generator;
    const auto& entry = library.require("pine_attic");
    SkySettings sky;
    sky.mode = SkyMode::Environment;
    sky.world.studioLight = entry.id;
    library.resolve(sky.world);
    const auto lit = generator.lighting(entry,sky,true);
    const auto sharp = generator.lighting(entry,sky,false);
    const auto rgb = [](const auto& shot, unsigned x, unsigned y) {
        auto offset = (shot.width*y+x)*4;
        return shot.rgba[offset] + shot.rgba[offset+1] + shot.rgba[offset+2];
    };
    sky.intensity = 0.F;
    const auto dark = generator.lighting(entry,sky,true);
    check(generator.lighting(entry,sky,false).rgba == sharp.rgba, "Light affected background");
    for (unsigned x : {166U,312U})
        check(rgb(lit,x,100)>0 && rgb(dark,x,100)==0, "Probe ignored intensity");
    sky.intensity = 1.F;
    sky.world.backgroundBlur = .97F;
    const auto soft = generator.lighting(entry,sky,true);
    check(soft.rgba != lit.rgba && rgb(soft,166,100)==rgb(lit,166,100), "Blur affected probe");
    sky.world.backgroundBlur = 0.F;
    check(generator.lighting(entry,sky,false).rgba == sharp.rgba, "Zero blur failed to restore full preview");
    sky.world.backgroundExposure = -4.F;
    const auto under = generator.lighting(entry,sky,true);
    check(under.rgba != lit.rgba && rgb(under,312,100)==rgb(lit,312,100), "Exposure affected probe");
    sky.world.backgroundOpacity = 0.F;
    const auto hidden = generator.lighting(entry,sky,false);
    for (unsigned x = 0; x < hidden.width; ++x)
        check(rgb(hidden,x,98) == rgb(hidden,0,0), "Opacity zero left visible texels");
    sky.world.backgroundOpacity = 1.F;
    sky.world.backgroundExposure = 0.F;
    sky.rotationDegrees = 11.25F;
    const auto shifted = generator.lighting(entry,sky,false);
    for (unsigned y = 0; y < sharp.height; y += 3)
        for (unsigned x = 0; x + 32 < sharp.width; ++x)
            check(rgb(shifted,x,y) == rgb(sharp,x+32,y), "Panorama preview is not texel-aligned");
    sky.mode = SkyMode::Procedural;
    const auto procedural = generator.lighting(entry,sky,false);
    sky.world.backgroundBlur = .8F;
    check(procedural.rgba != sharp.rgba && generator.lighting(entry,sky,false).rgba == procedural.rgba,
          "Procedural sky still displays the panorama");
    sky.mode = SkyMode::Solid;
    check(generator.lighting(entry,sky,false).rgba == hidden.rgba, "Solid sky is not solid");
    sky.mode = SkyMode::Environment;
    sky.world.backgroundBlur = 0.F;
    sky.rotationDegrees = 71.F;
    check(generator.lighting(entry,sky,false).rgba != sharp.rgba, "Preview ignored rotation");
    const auto sheet = StudioLightPreview::contactSheet(library.entries());
    check(sheet.width == 480 && sheet.height == 240 && rgb(sheet,40,40)>0, "Empty catalog");
}
#endif
} // namespace

int main() {
    const auto unique = std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
    const auto folder = std::filesystem::temp_directory_path() / ("azure-world-" + unique);
    if (!std::filesystem::create_directory(folder)) return 1;
    const auto path = folder / "world.azscene";
    try {
        checkLibrary();
        checkSettings(path);
        checkProject(folder / "project");
#ifdef AZURERENDER_HAS_IMGUI
        checkPreview();
#endif
        std::filesystem::remove_all(folder);
        std::cout << "Studio world projections, edits, history and round trips passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::filesystem::remove_all(folder);
        std::cerr << error.what() << '\n';
        return 1;
    }
}
