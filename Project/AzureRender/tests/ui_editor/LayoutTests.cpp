#include "plugins/ui_editor/layout/Layout.hpp"
#include "plugins/ui_editor/preview/NativePreview.hpp"
#include "plugins/ui_editor/UiEditorPlugin.hpp"
#include "editor/EditorSession.hpp"
#include "assets/image/ImageEncoder.hpp"
#include <RmlUi/Core/Core.h>
#include <cmath>
#include <fstream>

using namespace azurerender;
using namespace azurerender::ui_editor;
namespace {
using Json = nlohmann::json;

void checkLayout(bool ok, const char* reason) { if (!ok) throw std::runtime_error(reason); }

void expect(const Json& sample, const Rect& expected) {
    if (!sample.contains("bounds")) throw std::runtime_error("No RmlUi bounds: " + sample.dump());
    const auto actual = sample.at("bounds").get<Rect>();
    for (int i = 0; i < 4; ++i) if (std::abs(expected[i] - actual[i]) > .1f)
        throw std::runtime_error("Expected " + Json(expected).dump() + " from RmlUi, received " + sample.dump());
}

void atlas(const Project& project, const std::filesystem::path& assets) {
    const std::vector<unsigned char> white(8 * 8 * 4, 255);
    writeRgba8Png(assets / "block.png", 8, 8, white.data());
    std::ofstream(assets / "atlas.rml") <<
        "<rml><head><style>@spritesheet test { src: block.png; outer: 0px 0px 8px 8px;"
        "inner: 2px 2px 4px 4px; } body, img, div { display: block; }</style></head>"
        "<body><img id='crop' src='block.png' /><div id='panel' style='width: 24dp; height: 24dp;'></div></body></rml>";
    UiFiles files;
    UiDocumentModel draft(files.load(project, "assets:/atlas.rml", false));
    Change crop;
    crop.attributes["rect"] = "2 2 4 4";
    UiDocumentModel withCrop(draft.patch(draft.find("crop"), crop));
    Change patch;
    patch.styles["decorator"] = "ninepatch(outer, inner, 1) border-box";
    UiDocumentModel model(withCrop.patch(withCrop.find("panel"), patch));
    auto frame = renderPreview({project, files, model, 640, 360, 1.5f});
    bool cropped = false, sliced = false;
    for (const auto& mesh : frame.meshes) {
        if (!mesh.texture || mesh.texture->width != 8) continue;
        if (mesh.indices.size() == 54) sliced = true;
        if (mesh.indices.size() == 6 && mesh.vertices.front().uv == Point{.25f, .25f}) cropped = true;
    }
    if (!cropped || !sliced || frame.boxes.at(model.find("panel")).border[2] != 36) {
        Json result{{"cropped", cropped}, {"sliced", sliced}, {"warnings", frame.warnings},
                    {"crop", frame.boxes.at(model.find("crop")).border},
                    {"panel", frame.boxes.at(model.find("panel")).border}};
        for (const auto& mesh : frame.meshes) result["meshes"].push_back({
            {"indices", mesh.indices.size()}, {"width", mesh.texture ? mesh.texture->width : 0},
            {"uv", mesh.vertices.at(0).uv}});
        throw std::runtime_error("Atlas, nine-slice or density: " + result.dump());
    }
}
} // namespace

void verifyLayout(const std::filesystem::path& root) {
    const Rect box{20, 20, 100, 80};
    Guides guides;
    for (int handle : handles) {
        const auto next = adjust(box, handle, {4, 6}, {}, 0, guides);
        checkLayout(next[0] == (handle & left ? 24 : 20) && next[1] == (handle & top ? 26 : 20) &&
                    next[0] + next[2] == (handle & right ? 124 : 120) &&
                    next[1] + next[3] == (handle & bottom ? 106 : 100), "resize edge changed opposite side");
    }
    auto next = adjust(box, 0, {29, -18}, {{0, 0, 200, 200}}, 4, guides);
    checkLayout(next == Rect{50, 0, 100, 80} && guides.x == 100 && guides.y == 0, "center and edge snap");

    namespace fs = std::filesystem;
    auto dir = root / "preview";
    fs::copy("tests/ui_editor/fixtures/hud", dir, fs::copy_options::recursive);
    EditorPluginRegistry catalog;
    ui_editor::registerPlugin(catalog);
    EditorSession session(EditorContext::openProject(dir / "project.azureproject"), catalog);
    const auto edit = [&](const std::string& id, Json args = nullptr) {
        if (args.is_null()) args = Json::object();
        const auto result = session.edit(id, std::move(args));
        if (!result) throw std::runtime_error(id + " " + result.diagnostics.dump());
        return result.value;
    };
    const auto measure = [&] { return edit("ui.measure"); };
    for (const auto& item : palette()) {
        edit("ui.insert", {{"kind", item.kind}});
        const auto frame = measure();
        if (!frame.contains("bounds") || !usable(frame.at("bounds").get<Rect>()))
            throw std::runtime_error(std::string("No visible palette rectangle: ") + item.kind);
        edit("history.undo");
    }
    edit("ui.select", {{"id", "fill"}});
    expect(measure(), {96, 80, 168, 28});
    edit("ui.select", {{"id", "inspect"}});
    edit("ui.patch", {{"attributes", {{"data-bind", "message"}}}});
    edit("ui.mock", {{"file", "assets:/bindings.json"}, {"language", "en"}, {"state", "hover"}});
    const auto button = [&]() -> Json {
        const auto frame = measure();
        for (const auto& node : frame.at("nodes")) if (node.at("id") == "inspect") return node;
        throw std::runtime_error("Missing preview button");
    };
    const auto preview = button();
    checkLayout(preview.at("text") == "Continue?" && preview.at("computed").at("background-color") == "#8b63fc",
                "explicit binding or simulated button state");
    edit("history.undo");
    checkLayout(button().at("text") == "Inspect" && !edit("ui.describe").at("dirty").get<bool>(),
                "mock preview changed edit history");
    edit("ui.mock", {{"file", ""}});
    edit("ui.select", {{"id", "health"}});
    auto frame = measure();
    expect(frame, {96, 80, 224, 28});
    checkLayout(frame.at("meshes").get<int>() > 4 && !Rml::GetSystemInterface(), "native drawing or lifetime");
    edit("ui.rule", {{"href", "hud.rcss"}, {"selector", "#health"}, {"styles", {{"width", "300px"}}}});
    expect(measure(), {96, 80, 300, 28});
    checkLayout(!session.edit("ui.patch", {{"styles", {{"background-color", "invalid-color"}}}}),
                "invalid RCSS value");
    edit("history.undo");
    edit("ui.anchor", {{"name", "center"}});
    expect(measure(), {528, 346, 224, 28});
    expect(edit("ui.canvas", {{"width", 720}, {"height", 1280}}), {248, 626, 224, 28});
    edit("ui.anchor", {{"name", "bottom-right"}});
    expect(edit("ui.canvas", {{"width", 1280}, {"height", 800}}), {1056, 772, 224, 28});
    edit("ui.anchor", {{"name", "stretch"}});
    expect(measure(), {0, 0, 1280, 800});
    edit("history.undo");
    expect(measure(), {1056, 772, 224, 28});
    edit("ui.select", {{"id", "accept"}});
    edit("ui.anchor", {{"name", "center"}});
    expect(measure(), {1021, 639, 110, 38});
    edit("ui.patch", {{"styles", {{"background-color", "#da7524"}, {"font-size", "18px"},
        {"border-radius", "6px"}, {"padding", "2px 3px"}, {"opacity", "0.8"}, {"text-align", "right"}}}});
    const auto styled = measure();
    const auto& fields = styled.at("nodes").back().at("computed");
    checkLayout(fields.at("background-color") == "#da7524" && fields.at("text-align") == "right",
                "inline inspector preview");
    checkLayout(!Rml::GetSystemInterface(), "RmlUi preview leaked its global interfaces");
    atlas(session.context().project(), dir / "assets");
}
