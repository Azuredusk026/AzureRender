#include "animation/PresentedPose.hpp"
#include "assets/AssetDeformation.hpp"
#include "editor/animation/AnimationOperations.hpp"
#include "render/MorphGpuData.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>

namespace {
using namespace azurerender;
using Json = nlohmann::json;
namespace fs = std::filesystem;

void require(bool condition, const std::string& message) {
    if (!condition) throw std::runtime_error(message);
}

std::string read(const fs::path& path) {
    std::ifstream file(path, std::ios::binary);
    require(file.good(), "Read " + path.u8string());
    return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
}

void write(const fs::path& path, const std::string& bytes) {
    std::ofstream file(path, std::ios::binary);
    file << bytes;
    file.close();
    require(file.good(), "Write " + path.u8string());
}

Json apply(EditorSession& session, const std::string& id, Json args = Json::object(), const std::string& key = "") {
    const auto result = session.edit(id, std::move(args), key);
    require(static_cast<bool>(result), id + " failed: " + result.diagnostics.dump());
    return result.value;
}

NodeAnimationFrame presented(const EditorSession& session, const std::string& node) {
    const auto frames = session.animationFrames();
    const auto matches = [&](const auto& frame) { return frame.node == node; };
    require(std::count_if(frames.begin(), frames.end(), matches) == 1, "Exactly one frame per node");
    return *std::find_if(frames.begin(), frames.end(), matches);
}

void createFixture(const fs::path& source, const fs::path& root) {
    fs::create_directories(root);
    fs::copy_file(source / "project.azureproject", root / "project.azureproject");
    fs::copy(source / "assets", root / "assets", fs::copy_options::recursive);
    const auto model = root / "assets/hero.gltf";
    auto gltf = Json::parse(read(model));
    auto& mesh = gltf.at("meshes").at(0);
    auto& prim = mesh.at("primitives").at(0);
    const auto delta = prim.at("targets").at(0);
    prim["targets"] = Json::array();
    mesh["weights"] = Json::array();
    auto& names = mesh["extras"]["targetNames"] = Json::array();
    for (std::size_t i = 0; i < kMorphTargetBudget; ++i) {
        prim["targets"].push_back(delta);
        mesh["weights"].push_back(0);
        names.push_back("Channel-" + std::to_string(i));
    }
    const auto second = prim;
    mesh.at("primitives").push_back(second);
    write(model, gltf.dump());

    // A static model has no animator. Two mesh nodes and several primitives
    // exercise independent per-node weights and fallback names.
    const auto cube = root / "assets/cube.gltf";
    auto staticModel = Json::parse(read(cube));
    auto& staticMesh = staticModel.at("meshes").at(0);
    for (auto& primitive : staticMesh.at("primitives"))
        primitive["targets"] = Json::array({{{"POSITION", 0}}});
    staticMesh["weights"] = {0.25};
    staticMesh["extras"]["targetNames"] = Json::array({""});
    staticModel.at("nodes").push_back({{"name", "other"}, {"mesh", 0}});
    staticModel.at("scenes").at(0).at("nodes").push_back(1);
    write(cube, staticModel.dump());

    // A scene-supplied pose must remain the source until an explicit timeline
    // takes over. Clearing it returns to the same scene sample.
    write(root / "npr-study.json", R"({
        "schemaVersion":1,"scenes":[{"file":"assets:/courtyard.azurelevel","label":"Review",
        "camera":"camera","subject":"hero","clip":1,"seconds":1,"initialTime":0.25,"animate":false}]
    })");
}

void checkStepping(EditorSession& session) {
    const Json node = {{"node", "hero"}};
    auto source = presented(session, "hero");
    require(source.time == .25 && source.clip == 1, "Initial pose comes from the host");
    require(apply(session, "animation.morph.describe", node).at("active") == false,
            "Reading morph data must not install a timeline");
    require(apply(session, "animation.describe").empty(), "No tracks created by inspecting a model");
    apply(session, "animation.fps", {{"node", "hero"}, {"fps", 24}});
    apply(session, "animation.step", {{"node", "hero"}, {"frames", 1}});
    require(presented(session, "hero").time == 7. / 24 && presented(session, "hero").clip == 1,
            "First step is relative to the host sample");
    const auto live = apply(session, "animation.describe");
    const auto probe = apply(session, "animation.sample", {{"node", "hero"}, {"time", .125}}).at("hero");
    require(probe.at("time") == .125 && probe.at("clip") == 0 && probe.at("state") == "idle",
            "Read-only sampling follows the level state");
    require(apply(session, "animation.describe") == live, "Sampling must leave the live track untouched");
    apply(session, "history.undo");
    require(presented(session, "hero").time == .25, "Undo one frame");
    apply(session, "animation.sample", {{"node", "guide"}, {"time", .5}});
    require(!session.animations().active("guide"), "Sampling must not create a track or invalidate redo");
    apply(session, "history.redo");
    require(presented(session, "hero").time == 7. / 24, "Redo one frame");
    for (const auto fps : {24, 30, 60}) {
        apply(session, "animation.fps", {{"node", "hero"}, {"fps", fps}});
        apply(session, "animation.reset", node);
        apply(session, "animation.step", {{"node", "hero"}, {"frames", -1}});
        require(presented(session, "hero").time == 0, "Reverse is clamped at zero");
        apply(session, "animation.play", node);
        apply(session, "animation.step", {{"node", "hero"}, {"frames", 1}});
        session.advance(.25);
        const auto state = apply(session, "animation.describe").at("hero");
        require(!state.at("playing").get<bool>() && state.at("frame") == 1 && state.at("total") == fps &&
                state.at("time") == 1. / fps, "Single stepping pauses on a frame at the selected FPS");
        apply(session, "animation.step", {{"node", "hero"}, {"frames", -1}});
        require(presented(session, "hero").time == 0, "Back and forward are exact inverses");
        apply(session, "animation.seek", {{"node", "hero"}, {"time", 1.}});
        apply(session, "animation.step", {{"node", "hero"}, {"frames", 1}});
        require(presented(session, "hero").time == 1., "Forward is clamped at the measured clip end");
    }
    const auto before = apply(session, "animation.describe");
    require(!session.edit("animation.fps", {{"node", "hero"}, {"fps", 25}}), "Reject unsupported FPS");
    require(!session.edit("animation.step", {{"node", "hero"}, {"frames", 0}}), "Reject zero step");
    require(!session.edit("animation.step", {{"node", "hero"}, {"frames", -2}}), "Reject multi-frame step");
    require(!session.edit("animation.seek", {{"node", "hero"}, {"time", std::numeric_limits<double>::infinity()}}),
            "Reject infinite seek");
    require(apply(session, "animation.describe") == before, "Invalid step leaves the track unchanged");
    apply(session, "animation.clear", node);
    require(presented(session, "hero").time == .25, "Clearing a track restores the host sample");
}

void checkMorphs(EditorSession& session, const fs::path& root) {
    const Json node = {{"node", "hero"}};
    const auto targets = apply(session, "animation.morph.describe", node).at("targets");
    require(targets.size() == 64 && targets.at(63).at("name") == "Channel-63",
            "One ordered set of 64 targets across repeated primitives");
    const auto morph = [&](int index, double weight, const std::string& key = "") {
        apply(session, "animation.morph.preview", {{"node", "hero"}, {"index", index}, {"weight", weight}}, key);
    };
    morph(0, 1.);
    morph(63, .125, "slider");
    morph(63, .75, "slider");
    apply(session, "history.end-edit");
    apply(session, "history.undo");
    require(presented(session, "hero").morphOverrides.at(63) == 0, "One undo restores an entire drag");
    apply(session, "history.redo");
    apply(session, "animation.step", {{"node", "hero"}, {"frames", 1}});
    auto frame = presented(session, "hero");
    require(frame.morphOverrides.size() == 64 && frame.morphOverrides.front() == 1 &&
            frame.morphOverrides.back() == .75F, "Stepping retains both boundary overrides");
    const auto model = loadGltfAsset((root / "assets/hero.gltf").u8string());
    auto sampled = samplePresentedAnimationPose(model, frame);
    applyMorphOverrides(model, sampled, frame.morphOverrides);
    const auto gpu = flattenMorphGpuWeights(model, sampled);
    require(gpu.size() == 128 && gpu.at(0) == 1.F && gpu.at(63) == .75F && gpu.at(127) == .75F,
            "Compute deformation receives both primitive weight slices");

    const auto before = apply(session, "animation.describe");
    for (const int index : {-1, 64})
        require(!session.edit("animation.morph.preview", {{"node", "hero"}, {"index", index}, {"weight", 0.}}),
                "Reject out-of-range morph index");
    for (const auto invalid : {-0.0001, 1.0001, std::numeric_limits<double>::quiet_NaN(),
                               std::numeric_limits<double>::infinity(), -std::numeric_limits<double>::infinity()}) {
        require(!session.edit("animation.morph.preview", {{"node", "hero"}, {"index", 0}, {"weight", invalid}}),
                "Reject illegal operation weight");
        bool rejected = false;
        try { session.animations().setMorph(session.context(), "hero", 0, invalid); }
        catch (const std::invalid_argument&) { rejected = true; }
        require(rejected, "Reject illegal service weight");
    }
    require(!session.edit("animation.morph.preview", {{"node", "guide"}, {"index", 1}, {"weight", .5}}),
            "Respect the model's actual target count");
    require(apply(session, "animation.describe") == before, "A failed first edit cannot leave a track behind");

    apply(session, "animation.morph.search", {{"query", "63"}});
    require(apply(session, "animation.morph.describe", node).at("search") == "63", "Search is observable");
    apply(session, "history.undo");
    require(apply(session, "animation.morph.describe", node).at("search") == "", "Search is undoable");

    const Json save = {{"node", "hero"}, {"name", "Both"}};
    const auto file = root / "config/expression-Both.json";
    require(!session.edit("animation.expression.save", {{"node", "hero"}, {"name", "../outside"}}),
            "Reject escaping export paths");
    const auto receipt = apply(session, "animation.expression.save", save);
    const auto serialized = read(file);
    const auto encoded = Json::parse(serialized);
    require(encoded == receipt.at("preset") && encoded.at("schemaVersion") == 1, "Reopen the exported expression");
    const auto pose = expressionPoseFromJson(encoded);
    const auto restored = applyExpressionPose(model, bindAnimationPose(model), pose);
    require(flattenMorphGpuWeights(model, restored) == gpu, "Expression restores the exact sampled weights");
    require(!session.edit("animation.expression.save", save) && read(file) == serialized,
            "Saving an existing name never overwrites a file");
    apply(session, "history.undo");
    require(!fs::exists(file), "Undo removes this export");
    write(file, "independent replacement");
    require(!session.edit("history.redo") && read(file) == "independent replacement",
            "Reject redo over a replacement file");
    fs::remove(file);
    apply(session, "history.redo");
    require(read(file) == serialized, "Redo restores the exact approved bytes");
    write(file, "external edit");
    require(!session.edit("history.undo") && read(file) == "external edit", "Undo protects external changes");
    write(file, serialized);

    apply(session, "animation.morph.reset", node);
    require(presented(session, "hero").morphOverrides == std::vector<float>(64), "Reset all channels");
    apply(session, "history.undo");
    require(presented(session, "hero").morphOverrides == frame.morphOverrides, "Undo restores the full vector");

    const auto staticView = apply(session, "animation.morph.describe", {{"node", "ground"}});
    require(staticView.at("targets").size() == 2 && staticView.at("targets").at(0).at("name") == "Target #0",
            "Unnamed targets on a static model need no animator");
    apply(session, "animation.morph.preview", {{"node", "ground"}, {"index", 1}, {"weight", .875}});
    const auto shape = loadGltfAsset((root / "assets/cube.gltf").u8string());
    const auto weights = flattenMorphGpuWeights(shape, samplePresentedAnimationPose(shape, presented(session, "ground")));
    require(weights == std::vector<float>({.25F, .25F, .875F, .875F}), "Independent mesh nodes retain distinct weights");
    apply(session, "animation.expression.save", {{"node", "ground"}, {"name", "Static"}});
    const auto saved = expressionPoseFromJson(Json::parse(read(root / "config/expression-Static.json")));
    require(flattenMorphGpuWeights(shape, applyExpressionPose(shape, bindAnimationPose(shape), saved)) == weights,
            "Empty source names retain an exportable identity on each mesh node");
    const auto guide = apply(session, "animation.morph.describe", {{"node", "guide"}});
    require(guide.at("targets").at(0).at("name") == "Target #0", "Show a label for an unnamed glTF target");
    require(shape.morphRanges.front().targets.front().name == "target-0", "Retain the stable binding ID");
}

void checkStandalone(const fs::path& root) {
    auto scene = SceneDocument::fromAsset(root / "assets/hero.gltf");
    auto context = std::make_shared<EditorContext>(scene, root / "standalone.azscene");
    EditorSession editor(context);
    apply(editor, "animation.step", {{"node", "root"}, {"frames", 1}});
    apply(editor, "animation.morph.preview", {{"node", "root"}, {"index", 63}, {"weight", .75}});
    const auto sampled = presented(editor, "root");
    require(sampled.time == 1. / 30 && sampled.morphOverrides.at(63) == .75F && !context->dirty(),
            "Direct model inspection requires neither a project nor a component");
    context->notifyAssetVersionChanged();
    editor.advance(0);
    require(editor.animations().frames().empty(), "Standalone asset reload must drop stale poses");
}

void checkCombinedBudget(const fs::path& root) {
    // Both nodes are legal glTF inputs. Their combined 66 independent slots
    // exceed the editor preview budget for a single scene instance.
    const auto file = root / "assets/cube.gltf";
    auto model = Json::parse(read(file));
    auto& mesh = model.at("meshes").at(0);
    mesh.erase("extras");
    mesh["weights"] = std::vector<float>(33);
    for (auto& primitive : mesh.at("primitives"))
        primitive["targets"] = std::vector<Json>(33, Json{{"POSITION", 0}});
    write(file, model.dump());
    auto context = EditorContext::openProject(root / "project.azureproject");
    EditorSession session(context);
    const auto rejected = session.edit("animation.morph.describe", {{"node", "ground"}});
    require(!rejected && rejected.diagnostics.dump().find("target budget") != std::string::npos,
            "Reject oversized target sets before publishing a preview");
    require(session.animations().frames().empty() && !context->dirty(), "Over-limit input has no side effects");
}

}  // namespace

int main(int argc, char** argv) {
    if (argc != 2) return 2;
    try {
        const auto root = fs::temp_directory_path() / ("azure-preview-" +
            std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
        createFixture(argv[1], root);
        const auto level = root / "assets/courtyard.azurelevel";
        const auto original = read(level);
        {
            auto context = EditorContext::openProject(root / "project.azureproject");
            EditorSession session(context);
            const auto document = context->documentContent();
            checkStepping(session);
            checkMorphs(session, root);
            require(context->documentContent() == document && !context->dirty() && context->undoCount() == 0,
                    "Preview history remains outside the level document");
            require(read(level) == original, "Level bytes are unchanged");
            context->assets().refresh();
            session.advance(0);
            require(apply(session, "animation.describe").empty(), "Reload releases stale tracks");
        }
        checkStandalone(root);
        checkCombinedBudget(root);
        fs::remove_all(root);
        std::cout << "Frame stepping, morph preview, export and session history passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
