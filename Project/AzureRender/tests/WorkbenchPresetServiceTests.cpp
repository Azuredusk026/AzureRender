#include "plugins/narrative/NarrativePlugin.hpp"
#include "plugins/narrative/NarrativeDocument.hpp"
#include "assets/Layered2DState.hpp"
#include "editor/EditorSession.hpp"
#include "editor/workbench/WorkbenchPresetFiles.hpp"
#include "editor/workbench/WorkbenchPresetService.hpp"
#include "runtime/LevelRenderSettings.hpp"

#include <array>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <limits>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {
using namespace azurerender;
using Json = nlohmann::json;
namespace fs = std::filesystem;

void require(bool passed, const std::string& message) {
    if (!passed) throw std::runtime_error(message);
}

std::string read(const fs::path& path) {
    std::ifstream input(path, std::ios::binary);
    require(input.good(), "Cannot open " + path.u8string());
    return {std::istreambuf_iterator<char>(input), {}};
}

void write(const fs::path& path, const std::string& bytes) {
    std::ofstream output(path, std::ios::binary | std::ios::trunc);
    output << bytes;
    output.close();
    require(output.good(), "Cannot write " + path.u8string());
}

Json edit(EditorSession& session, const std::string& id, Json parameters = Json::object(),
          const std::string& key = {}) {
    const auto result = session.edit(id, std::move(parameters), key);
    if (!result) throw std::runtime_error(id + ": " + result.diagnostics.dump());
    return result.value;
}

void reject(EditorSession& session, const std::string& id, Json parameters = Json::object()) {
    const auto result = session.edit(id, std::move(parameters));
    require(!result && !result.diagnostics.empty(), "Invalid operation accepted: " + id);
}

struct ProjectFixture {
    fs::path root = fs::temp_directory_path() / ("azure-workbench-" + newDocumentIdentity());
    fs::path project = root / "project.azureproject";
    fs::path level = root / "assets/startup.azurelevel";
    fs::path drafts = root / "config/workbench-presets.json";
    explicit ProjectFixture(bool inspect = false) {
        require(fs::create_directory(root), "Fixture root collision");
        fs::create_directory(level.parent_path());
        write(project, Json{{"schemaVersion", 1}, {"name", "Lighting fixture"}, {"plugins", inspect ? Json::array({"narrative"}) : Json::array()}, {"id", "lighting"},
            {"mounts", Json::array({{{"name", "assets"}, {"path", "assets"}}})},
            {"startupScene", "assets:/startup.azurelevel"}}.dump());
        write(level, Json{{"schemaVersion", 1}, {"id", "preview"}, {"sceneType", "sample"},
            {"resources", Json::array()}, {"nodes", Json::array({{{"id", "light"}}})}}.dump());
    }
    ~ProjectFixture() {
        std::error_code ignored;
        fs::remove_all(root, ignored);
    }
};

void catalog(EditorSession& editor, bool dynamic = true) {
    editor.workbenchPresets().setCatalog({{"inspection", {"lighting"}}, {"unlit", {}}},
                                         {"lighting", "fog"}, dynamic);
}

const Json look = {
    {"pipelineId", "inspection"}, {"featureIds", {"lighting", "fog"}},
    {"renderPath", 2}, {"localLightStrength", .25}, {"outline", 1.5}, {"shadowRadius", 5.5},
    {"exposure", -1.25}, {"skyMode", 2}, {"skyColor", {.25, .5, .75}}, {"skyIntensity", 3.5},
    {"skyRotation", -90}, {"antiAliasing", 4},
    {"layeredView", 3}, {"layeredLight", 1.25}, {"layeredWeather", 0}, {"layeredBlur", .625},
    {"bloomSoftKnee", .375}, {"bloomScatter", .75}, {"bloomThreshold", 1.5},
    {"whiteBalance", {-20, 6}}, {"toneCurve", "neutral"}, {"lutContribution", .625},
    {"gradeLift", {-.125, 0, .125}}, {"gradeGamma", {1., 1.25, .75}}, {"tint", {.875, 1, 1.125}},
    {"saturation", 1.125}, {"toneMapping", false}, {"lensDispersion", {.01, -.02}},
    {"lensRain", .625}, {"lensRipple", .375}, {"lensRadius", 7.5},
    {"lensFocus", 6.25}, {"lensRange", .75}, {"lensWeatherFirst", true},
    {"vignetteInner", .25}, {"vignetteStrength", .5}
};
const Json draft = {{"name", "Evening"}};

void requireLook(const RenderSettings& s) {
    require(s.lens.rain == .625F && s.lens.ripple == .375F && s.lens.radius == 7.5F &&
            s.lens.focus == 6.25F && s.lens.range == .75F && s.lens.weatherFirst,
            "Lens settings or pass order changed");
    require(s.pipeline && s.pipeline->pipelineId == "inspection" &&
            s.pipeline->featureIds == std::vector<std::string>{"lighting", "fog"} &&
            s.renderPath == RenderSettings::RenderPath::DynamicRendering && s.localLightStrength == .25F &&
            s.outline.strength == 1.5F && s.shadow.maximumFilterRadiusTexels == 5.5F &&
            s.grade.exposureEv == -1.25F && s.sky.mode == SkyMode::Solid &&
            s.sky.color == std::array<float, 3>{.25F, .5F, .75F} &&
            s.sky.intensity == 3.5F && s.sky.rotationDegrees == -90.F && s.antiAliasing == 4,
            "Pipeline, lighting, sky or sampling did not round trip");
    require(s.layered.view == 3 && s.layered.light == 1.25F && s.layered.weather == 0.F &&
            s.layered.blur == .625F, "2D view, lighting, weather or blur changed across the draft transaction");
    require(s.bloom.softKnee == .375F && s.bloom.scatter == .75F && s.bloom.threshold == 1.5F &&
            s.grade.whiteBalance == std::array<float, 2>{-20, 6} && s.grade.toneCurve == ToneCurve::Neutral &&
            s.grade.lift == std::array<float, 3>{-.125F, 0.F, .125F} &&
            s.grade.gamma == std::array<float, 3>{1.F, 1.25F, .75F} &&
            s.grade.tint == std::array<float, 3>{.875F, 1.F, 1.125F} &&
            s.grade.lutContribution == .625F && s.grade.saturation == 1.125F && !s.grade.toneMappingEnabled &&
            s.grade.lensDispersion == std::array<float, 2>{.01F, -.02F} &&
            s.grade.vignetteInner == .25F && s.grade.vignetteStrength == .5F,
            "The post-process draft did not survive apply, undo, reload or scene serialization");
}

void inspectSequence() {
    const ProjectFixture fixture(true);
    auto context = EditorContext::openProject(fixture.project);
    EditorSession editor(context, narrative::catalog());
    auto scene = std::make_shared<Layered2DScene>();
    auto& chip = scene->items.emplace_back();
    chip.id = "chip";
    chip.variants = {"blink", "talk"};
    scene->lights.emplace_back().range = 100;
    auto& service = editor.workbenchPresets();
    auto& preview = narrative::sequence(editor);
    preview.load(scene, Json::parse(R"({
        "charactersPerSecond": 2,
        "presets": {"tile":[["camera",0,0],["light",0,10,20,30],["pose","chip",0,0,1,1,0]],
                    "wet":[["rain",0.8],["exposure",1.25],["lensRipple",0],["gradeGamma",1,1,1]]},
        "nodes":[{"id":"pan","duration":2,"preset":"tile","text":"灯光",
            "tracks":[{"from":["camera",0,0],"to":["camera",64,0],"start":0,"end":2,"ease":"linear"},
                      {"from":["light",0,10,20,30],"to":["light",0,50,60,70],"start":0,"end":2,"ease":"smooth"}],
            "blink":{"item":"chip","period":1,"closedFor":0.25,"variant":1},
            "mouth":{"item":"chip","period":0.5,"variant":2}},
            {"id":"rain","duration":2,"text":"","preset":"wet","tracks":[
                {"from":["lensRipple",0],"to":["lensRipple",1],"start":0,"end":2,"ease":"smooth"},
                {"from":["gradeGamma",1,1,1],"to":["gradeGamma",0.5,1,1.5],"start":0,"end":2,"ease":"linear"}]}]})"));
    require(edit(editor, "workbench.sequence").at("nodes").size() == 2, "Sequence inspection lost a node");
    const auto seek = [&](const std::string& id, double t) {
        edit(editor, "workbench.sequence.seek", {{"node", id}, {"seconds", t}});
    };
    seek("pan", .375);
    require(preview.frame()->poses.at("chip").variant == 2, "Mouth did not follow the text clock");
    seek("pan", .75);
    require(preview.frame()->poses.at("chip").variant == 1 && preview.frame()->camera[0] == 24.F &&
            preview.frame()->lightVectors.at(0)[0] == 22.65625F, "A seek lost a track or the blink override");
    seek("rain", 1);
    require(preview.frame()->post.lensRipple == .5F && preview.frame()->post.gamma.value()[2] == 1.25F,
            "Lens and grading tracks must share the preview clock");
    require(preview.frame()->rain == .8F && preview.frame()->poses.empty() && preview.frame()->post.exposure == 1.25F,
            "A direct seek depends on the previous pose");
    reject(editor, "workbench.sequence.seek", {{"node", "absent"}});
    require(preview.cursor().id == "rain", "Failed seek moved the cursor");
    edit(editor, "history.undo");
    require(preview.cursor().id == "pan" && preview.frame()->camera[0] == 24.F, "Seek undo drifted");
    seek("", 0);
    require(!preview.frame() && !context->dirty(), "Sequence preview leaked into the level");
    edit(editor, "workbench.post.view", {{"view", "scene"}});
    auto frame = context->renderSettings();
    frame.lens.rain = .5F;
    service.previewFrame(frame, .8125F);
    require(!frame.lens.active() && service.controls(*context).lens.rain == .5F,
            "The scene view must bypass the lens without changing its parameters");
    reject(editor, "workbench.preview", {{"values", {{"lensRadius", 12.01}}}});
    reject(editor, "workbench.preview", {{"values", {{"lensFocus", 0}}}});
    reject(editor, "workbench.preview", {{"values", {{"lensWeatherFirst", 1}}}});
    require(service.controls(*context).bloom.scatter == .8125F && !frame.bloom.scatter,
            "The live scatter default must be visible without overriding scene inheritance");
    require(!frame.bloom.enabled && !frame.grade.toneMappingEnabled && service.controls(*context).bloom.enabled,
            "Inspecting the ungraded input changed the authored state");
    reject(editor, "workbench.post.view", {{"view", "invalid"}});
    edit(editor, "history.undo");
    require(service.postView() == "output" && !context->dirty(), "Post-process view undo failed");
}

void previewAndDrafts(const ProjectFixture& fixture) {
    const auto initial = read(fixture.level);
    auto context = EditorContext::openProject(fixture.project);
    auto host = context->renderSettings();
    context->attachRenderSettings(host);
    EditorSession editor(context);
    auto& service = editor.workbenchPresets();
    catalog(editor, false);
    const auto document = context->documentContent();
    const auto description = edit(editor, "workbench.describe");
    require(description.at("drafts").empty() && !fs::exists(fixture.drafts),
            "Listing must not create a library");
    require(description.at("hasStorage").get<bool>() && description.at("pipelines").size() == 2 &&
            description.at("features") == Json::array({"lighting", "fog"}) &&
            !description.at("dynamicSupported").get<bool>(), "Catalog discovery disagrees with the device");
    edit(editor, "workbench.draft.name", draft);
    require(service.draftName() == "Evening", "Draft chooser did not update the document's form");
    edit(editor, "history.undo");
    require(service.draftName() == description.at("name").get<std::string>(), "Undo of draft name failed");
    reject(editor, "workbench.apply-to-level");
    reject(editor, "workbench.preview", {{"values", look}});
    catalog(editor);
    auto before = host;
    before.localLightStrength = .5F;
    before.grade.whiteBalance = {11.F, -9.F};
    before.bloom.scatter = .375F;
    before.renderPath = RenderSettings::RenderPath::Subpasses;
    service.previewFrame(before);
    const auto values = edit(editor, "workbench.preview", {{"values", {{"exposure", 2.0}}}});
    require(values.at("values").at("renderPath") == 1 && values.at("values").at("localLightStrength") == .5,
            "Sparse preview must preserve other live inputs");
    auto sparse = before;
    service.apply(sparse);
    require(sparse.grade.whiteBalance == before.grade.whiteBalance && sparse.bloom.scatter == .375F &&
            sparse.grade.exposureEv == 2.F && sparse.renderPath == before.renderPath &&
            sparse.localLightStrength == before.localLightStrength, "Sparse overlay changed unrelated fields");
    edit(editor, "history.undo");
    require(!service.active(), "Undo must remove the first preview edit");
    edit(editor, "history.redo");
    require(service.active(), "Redo must restore the preview");
    edit(editor, "workbench.preview", {{"values", {{"renderPath", 0}, {"localLightStrength", 2.0}}}});
    reject(editor, "workbench.preview", {{"release", "missing"}});
    reject(editor, "workbench.preview", {{"release", "renderPath"}, {"values", {{"exposure", -1}}}});
    edit(editor, "workbench.preview", {{"release", "renderPath"}});
    require(!service.renderPath() && service.localLightStrength() == 2.F &&
            service.controls(*context).grade.exposureEv == 2.F, "Release lost unrelated draft fields");
    edit(editor, "history.undo");
    require(service.renderPath() == RenderSettings::RenderPath::Traditional, "Release was not undoable");
    edit(editor, "history.undo");
    edit(editor, "workbench.preview", {{"release", "exposure"}});
    require(!service.active(), "Releasing the last override kept a stale overlay");
    edit(editor, "history.undo");
    edit(editor, "workbench.preview", {{"values", {{"exposure", 1.5}}}}, "ev");
    edit(editor, "workbench.preview", {{"values", {{"exposure", 1.0}}}}, "ev");
    edit(editor, "history.cancel-edit");
    require(service.controls(*context).grade.exposureEv == 2.F && !context->dirty(),
            "Cancellation must restore the pre-drag preview without changing the level");
    edit(editor, "workbench.preview", {{"values", {{"exposure", -4.0}}}}, "ev");
    edit(editor, "workbench.preview", {{"values", {{"exposure", -2.0}}}}, "ev");
    edit(editor, "history.end-edit");
    edit(editor, "history.undo");
    require(service.controls(*context).grade.exposureEv == 2.F, "Drag must undo as one operation");
    edit(editor, "workbench.preview", {{"values", look}});
    auto allocation = host;
    service.applyAllocation(allocation);
    require(allocation.pipeline && allocation.antiAliasing == 4 &&
            allocation.grade.exposureEv == host.grade.exposureEv, "Allocation must use only structural settings");
    service.previewFrame(allocation);
    requireLook(allocation);
    edit(editor, "workbench.preview", {{"values", {{"layeredView", 6}}}});
    require(service.layeredView() == 6 && service.controls(*context).layered.view == 6,
            "The graph toggle failed to bypass layered rendering");
    edit(editor, "workbench.preview", {{"values", {{"layeredView", 0}}}});
    require(service.layeredView() == 0 && service.controls(*context).layered.light == 1.25F,
            "Composite must clear the debug view while preserving authored lighting");
    edit(editor, "history.undo");
    require(service.layeredView() == 6, "Undo did not restore 2D bypass");
    edit(editor, "history.undo");
    requireLook(service.controls(*context));
    require(!host.pipeline && host.grade.exposureEv == 0.F, "Bound level settings received preview data");
    const std::vector<Json> invalid = {
        Json::object(), {{"outline", 2.001}}, {{"outline", std::numeric_limits<double>::quiet_NaN()}},
        {{"shadowRadius", 0}}, {{"shadowRadius", 17}}, {{"renderPath", 3}}, {{"renderPath", 1.0}},
        {{"localLightStrength", -1}}, {{"localLightStrength", 2.01}}, {{"exposure", -9}},
        {{"skyMode", 3}}, {{"skyIntensity", std::numeric_limits<double>::infinity()}},
        {{"skyColor", {0, 1}}}, {{"skyColor", {.1, -.1, .3}}}, {{"skyRotation", 361}},
        {{"antiAliasing", 5}}, {{"antiAliasing", -1}}, {{"unknown", true}},
        {{"layeredView", 7}}, {{"layeredView", 1.5}}, {{"layeredWeather", -1}},
        {{"layeredLight", 2.1}}, {{"layeredBlur", -0.01}},
        {{"toneCurve", "unknown"}}, {{"toneMapping", 1}}, {{"whiteBalance", {42}}},
        {{"gradeLift", {0, 0}}}, {{"gradeGamma", {.125, 1, 1}}}, {{"tint", {1, 2, 3}}},
        {{"whiteBalance", {0, 105}}}, {{"bloomScatter", -1}}, {{"bloomSoftKnee", 1.2}},
        {{"lutContribution", 2}}, {{"lensDispersion", {0, .08}}},
        {{"pipelineId", "inspection"}}, {{"featureIds", Json::array()}},
        {{"pipelineId", "other"}, {"featureIds", Json::array()}},
        {{"pipelineId", "inspection"}, {"featureIds", {"fog", "fog"}}},
        {{"pipelineId", "inspection"}, {"featureIds", {"missing"}}}
    };
    for (const auto& patch : invalid) reject(editor, "workbench.preview", {{"values", patch}});
    requireLook(service.controls(*context));
    reject(editor, "workbench.draft.save", {{"name", " "}});
    reject(editor, "workbench.draft.save", {{"name", "hidden##label"}});
    reject(editor, "workbench.draft.save", {{"name", std::string(81, 'x')}});
    reject(editor, "workbench.draft.save", {{"name", "unsafe"}, {"path", fixture.level.u8string()}});
    edit(editor, "workbench.draft.save", draft);
    const auto bytes = read(fixture.drafts);
    require(Json::parse(bytes).at("schemaVersion") == 1, "Missing draft schema version");
    edit(editor, "history.undo");
    require(!fs::exists(fixture.drafts), "Undo of first save must restore an absent file");
    edit(editor, "history.redo");
    require(read(fixture.drafts) == bytes, "Redo must preserve exact sidecar bytes");
    reject(editor, "workbench.draft.save", draft);
    edit(editor, "workbench.reset");
    require(!service.active() && !service.controls(*context).pipeline, "Reset did not release the preview");
    require(!service.layeredView() && service.controls(*context).layered.view == host.layered.view,
            "The 2D debug view survived a draft reset");
    edit(editor, "workbench.draft.save", {{"name", "Evening"}, {"replace", true}});
    require(read(fixture.drafts) != bytes, "Explicit update did not replace the selected draft");
    edit(editor, "history.undo");
    require(read(fixture.drafts) == bytes, "Undo did not restore overwritten bytes");
    edit(editor, "workbench.draft.apply", draft);
    requireLook(service.controls(*context));
    edit(editor, "history.undo");
    require(!service.active(), "Undo must restore the pre-apply state");
    edit(editor, "history.redo");
    edit(editor, "workbench.draft.delete", draft);
    require(edit(editor, "workbench.describe").at("drafts").empty(), "Deleted draft remains listed");
    edit(editor, "history.undo");
    require(read(fixture.drafts) == bytes, "Delete undo must be lossless");
    require(!context->dirty() && context->documentContent() == document, "Draft changes dirtied level data");
    require(editor.saveOnClose() && read(fixture.level) == initial, "Clean close rewrote the level");
    context->detachRenderSettings();
}

void externalChanges(const ProjectFixture& fixture) {
    EditorSession writer(EditorContext::openProject(fixture.project));
    EditorSession stale(EditorContext::openProject(fixture.project));
    catalog(writer);
    catalog(stale);
    const auto initial = read(fixture.drafts);
    edit(stale, "workbench.describe");
    edit(writer, "workbench.draft.save", {{"name", "Morning"}});
    const auto published = read(fixture.drafts);
    reject(stale, "workbench.draft.save", {{"name", "Noon"}});
    reject(stale, "workbench.draft.delete", draft);
    reject(stale, "workbench.draft.apply", draft);
    require(read(fixture.drafts) == published, "A stale session overwrote the library");
    require(edit(stale, "workbench.draft.reload").at("drafts").size() == 2, "Reload lost a draft");
    edit(stale, "history.undo");
    require(edit(stale, "workbench.describe").at("drafts").size() == 1 && read(fixture.drafts) == published,
            "Undoing a reload must restore only the in-memory directory");
    edit(stale, "history.redo");
    require(edit(stale, "workbench.describe").at("drafts").size() == 2, "Redo did not restore the new directory");
    write(fixture.drafts, published + "\n");
    reject(writer, "history.undo");
    require(read(fixture.drafts) == published + "\n", "Undo clobbered external changes");
    write(fixture.drafts, published);
    edit(writer, "history.undo");
    require(read(fixture.drafts) == initial, "A refused undo consumed history");
}

void rejectDamagedFiles(const ProjectFixture& fixture) {
    const auto original = read(fixture.drafts);
    const auto source = read(fixture.level);
    auto tooMany = Json::array();
    for (std::size_t i = 0; i <= WorkbenchPresetService::maxDrafts; ++i)
        tooMany.push_back({{"name", "draft-" + std::to_string(i)}, {"values", {{"outline", .5}}}});
    const std::vector<std::string> malformed = {
        "{", R"({"schemaVersion":2,"drafts":[]})", R"({"schemaVersion":1.0,"drafts":[]})",
        R"({"schemaVersion":1,"schemaVersion":1,"drafts":[]})",
        R"({"schemaVersion":1,"drafts":[],"extra":1})",
        original + '\0' + "garbage",
        Json{{"schemaVersion", 1}, {"drafts", tooMany}}.dump(),
        R"({"schemaVersion":1,"drafts":[{"name":"X","values":{"exposure":9}}]})",
        R"({"schemaVersion":1,"drafts":[{"name":"X","values":{"unknown":0}}]})",
        R"({"schemaVersion":1,"drafts":[{"name":"X","values":{"outline":1}},{"name":"X","values":{"outline":0}}]})",
        std::string(WorkbenchPresetFiles::maxBytes + 1, 'x')
    };
    EditorSession editor(EditorContext::openProject(fixture.project));
    catalog(editor);
    for (const auto& bytes : malformed) {
        write(fixture.drafts, bytes);
        reject(editor, "workbench.draft.reload");
        reject(editor, "workbench.draft.save", draft);
        require(read(fixture.drafts) == bytes, "Invalid file silently replaced");
    }
    write(fixture.drafts, original);
    edit(editor, "workbench.draft.reload");
    for (const auto* file : {"../unsafe.json", "nested/file.json", "startup.azurelevel", "bad.json.tmp"}) {
        bool rejected = false;
        try { WorkbenchPresetFiles::replace(editor.context(), file, {}, std::string("{}")); }
        catch (const EditRejection&) { rejected = true; }
        require(rejected, "Accepted an unsafe preset path");
    }
    const auto alias = fixture.drafts.parent_path() / "aliased.json";
    fs::create_hard_link(fixture.level, alias);
    bool refused = false;
    try { WorkbenchPresetFiles::replace(editor.context(), "aliased.json", source, std::string("{}")); }
    catch (const EditRejection&) { refused = true; }
    require(refused && read(alias) == source && read(fixture.level) == source, "Accepted an aliased level file");
    fs::remove(alias);
}

void applyToLevel(const ProjectFixture& fixture) {
    const auto initial = read(fixture.level);
    auto context = EditorContext::openProject(fixture.project);
    auto host = context->renderSettings();
    context->attachRenderSettings(host);
    EditorSession editor(context);
    catalog(editor, false);
    const auto info = edit(editor, "workbench.describe");
    require(!info.at("active").get<bool>() && info.at("drafts") == Json::array({"Evening"}),
            "Reopening a project must list drafts without applying them");
    reject(editor, "workbench.draft.apply", draft);
    catalog(editor);
    edit(editor, "workbench.draft.apply", draft);
    requireLook(editor.workbenchPresets().controls(*context));
    const auto* entry = editor.edits().registry().find("workbench.apply-to-level");
    require(entry && entry->descriptor.transactional && entry->descriptor.modifiesDocument,
            "Explicit apply must use a document transaction");
    const auto base = context->documentVersion();
    const auto batch = editor.edits().executeBatch({
        {"apply", "workbench.apply-to-level", Json::object(), base, {}},
        {"invalid", "render.settings", {{"values", {{"outline", -1.0}}}}, base, {}}
    });
    require(!batch && !context->dirty() && !host.pipeline, "A rejected batch leaked settings");
    edit(editor, "workbench.apply-to-level");
    requireLook(host);
    require(context->dirty() && read(fixture.level) == initial, "Apply must stage the level without saving");
    edit(editor, "history.undo");
    require(!context->dirty() && !host.pipeline && host.grade.exposureEv == 0.F, "Level undo failed");
    edit(editor, "history.redo");
    requireLook(host);
    edit(editor, "document.save");
    require(!context->dirty() && read(fixture.level) != initial, "Explicit save failed");
    context->detachRenderSettings();
    const auto reopened = EditorContext::openProject(fixture.project);
    requireLook(reopened->renderSettings());
}

void standalone(const ProjectFixture& fixture) {
    const auto folder = fixture.root / "standalone";
    fs::create_directory(folder);
    const auto path = folder / "tool.azscene";
    const auto scene = SceneDocument::fromAsset("mesh.gltf");
    scene.save(path);
    const auto original = read(path);
    EditorSession editor(std::make_shared<EditorContext>(scene, path));
    edit(editor, "workbench.preview", {{"values", {{"skyIntensity", 0.0}, {"antiAliasing", 0}}}});
    edit(editor, "workbench.draft.save", {{"name", "Black sky"}});
    edit(editor, "workbench.reset");
    edit(editor, "workbench.draft.apply", {{"name", "Black sky"}});
    auto effective = scene.renderSettings;
    editor.workbenchPresets().apply(effective);
    require(effective.sky.intensity == 0.F && effective.antiAliasing == 0 &&
            fs::is_regular_file(folder / "config/workbench-presets.json") &&
            !editor.context().dirty() && read(path) == original, "Standalone scene preview failed");
    catalog(editor);
    edit(editor, "workbench.preview", {{"values", look}});
    edit(editor, "workbench.apply-to-level");
    require(read(path) == original, "A staged application rewrote the standalone scene");
    edit(editor, "document.save");
    requireLook(SceneDocument::load(path).renderSettings);
    const auto saved = read(path);
    for (const auto& token : {"renderPath 1", "localLightStrength 0.7", "layeredView 0", "layeredWeather 1"}) {
        write(path, saved + "\n" + token + "\n");
        bool rejected = false;
        try { static_cast<void>(SceneDocument::load(path)); } catch (const std::exception&) { rejected = true; }
        require(rejected, "Duplicate standalone render setting accepted");
    }
    for (const auto& token : {"renderPath 3", "renderPath -1", "renderPath 1.0", "localLightStrength -0.1",
                              "localLightStrength 2.1", "localLightStrength true", "layeredView 7",
                              "layeredBlur 2.1", "layeredWeather false"}) {
        write(path, original + "\n" + token + "\n");
        bool rejected = false;
        try { static_cast<void>(SceneDocument::load(path)); } catch (const std::exception&) { rejected = true; }
        require(rejected, "Invalid standalone render setting accepted");
    }
    write(path, saved);
    auto defaults = encodeLevelRenderSettings(RenderSettings{});
    require(!defaults.contains("renderPath") && !defaults.contains("localLightStrength") &&
            !defaults.contains("layeredView") && !defaults.contains("layeredLight") &&
            !defaults.contains("layeredWeather") && !defaults.contains("layeredBlur"),
            "Default settings must not add fields to old levels");
    for (float strength : {0.F, 1.5F, 2.F}) {
        auto candidate = effective;
        decodeLevelRenderSettings(candidate, {{"localLightStrength", strength}});
        validateRenderSettings(candidate);
        require(encodeLevelRenderSettings(candidate).at("localLightStrength") == strength,
                "Local lighting strength did not round-trip through a level");
    }
    for (const Json& value : std::vector<Json>{{{"renderPath", 3}}, {{"renderPath", 1.0}},
              {{"localLightStrength", -0.1}}, {{"localLightStrength", 2.1}},
              {{"localLightStrength", std::numeric_limits<double>::infinity()}}}) {
        auto candidate = effective;
        bool rejected = false;
        try { decodeLevelRenderSettings(candidate, value); } catch (const std::exception&) { rejected = true; }
        require(rejected && candidate.renderPath == effective.renderPath &&
                candidate.localLightStrength == effective.localLightStrength, "Invalid level data was published");
    }
}

void retainedDocuments(const ProjectFixture& fixture) {
    const auto folder = fixture.root / "documents";
    fs::create_directory(folder);
    SceneDocument first;
    first.sceneId = "primary";
    SceneNode node;
    node.id = "pivot";
    node.name = "Pivot";
    first.nodes.push_back(node);
    first.save(folder / "primary.azscene");
    auto second = first;
    second.sceneId = "secondary";
    second.renderSettings.grade.exposureEv = -1.F;
    second.save(folder / "secondary.azscene");
    EditorSession editor(std::make_shared<EditorContext>(first, folder / "primary.azscene"));
    const auto primary = editor.context().documentId();
    edit(editor, "workbench.preview", {{"values", {{"exposure", 2.0}, {"layeredView", 4}}}});
    edit(editor, "document.open", {{"path", (folder / "secondary.azscene").u8string()}});
    editor.pollTasks();
    const auto secondary = editor.context().documentId();
    require(secondary != primary && !editor.workbenchPresets().active(),
            "The previous document's preview leaked across tabs");
    edit(editor, "workbench.preview", {{"values", {{"skyIntensity", 12.0}}}});
    edit(editor, "document.activate", {{"id", primary}});
    editor.pollTasks();
    const auto controls = [&] { return editor.workbenchPresets().controls(editor.context()); };
    require(controls().grade.exposureEv == 2.F && controls().sky.intensity == 1.F && controls().layered.view == 4,
            "Returning to the primary tab lost its sparse preview");
    edit(editor, "preview.simulate");
    reject(editor, "workbench.reset");
    reject(editor, "workbench.draft.save", draft);
    reject(editor, "workbench.apply-to-level");
    edit(editor, "preview.stop");
    require(controls().grade.exposureEv == 2.F && controls().layered.view == 4, "Stop discarded the edit preview");
    edit(editor, "history.undo");
    require(!editor.workbenchPresets().active(), "Undo changed the wrong document");
    edit(editor, "document.activate", {{"id", secondary}});
    editor.pollTasks();
    require(controls().grade.exposureEv == -1.F && controls().sky.intensity == 12.F && controls().layered.view == 0,
            "The secondary document must keep its own preview");
}
}  // namespace

int main() {
    try {
        ProjectFixture fixture;
        inspectSequence();
        previewAndDrafts(fixture);
        externalChanges(fixture);
        rejectDamagedFiles(fixture);
        applyToLevel(fixture);
        standalone(fixture);
        retainedDocuments(fixture);
        std::cout << "Workbench preview, versioned drafts, guarded history and explicit level transaction passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
