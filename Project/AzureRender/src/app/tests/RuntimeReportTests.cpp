#include "app/EngineKernel.hpp"
#include "app/reporting/GameObservation.hpp"
#include "app/reporting/RuntimeReport.hpp"
#include "foundation/PublishText.hpp"
#include "render/SceneFrameData.hpp"

#include <nlohmann/json.hpp>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>

namespace {
using namespace azurerender;
using Json = nlohmann::json;
namespace fs = std::filesystem;

void check(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}

void layers() {
    NodeAnimationFrame frame;
    frame.node = "root";
    frame.samples.push_back({7, .5, .25F, false, 1.5});
    check(!reporting::animation(frame).contains("layers"), "Empty layers changed the report");
    frame.clipLayers.emplace_back(); // An unbound track contributes no observation.
    for (unsigned i = 0; i < 5; ++i) {
        auto description = std::make_shared<AnimationClipLayer>();
        description->id = "channel-" + std::to_string(i);
        description->weight = .5F;
        description->visibilitySets.push_back({"selector", 5, {}});
        if (i == 4) description->blendMode = AnimationClipLayerBlend::Additive;
        auto& layer = frame.clipLayers.emplace_back();
        layer.layer = description;
        layer.gain = .25F;
        layer.state = "reading";
        layer.samples = frame.samples;
        layer.selections = {i};
    }
    const auto report = reporting::animation(frame);
    frame.clipLayers.clear();
    check(report.at("layers").size() == 5, "Layer count");
    unsigned i = 0;
    for (const auto& layer : report.at("layers")) {
        check(layer.at("id") == "channel-" + std::to_string(i) && layer.at("weight") == .125F &&
              layer.at("state") == "reading" && layer.at("selections").at("selector") == i &&
              layer.at("blendMode") == (i == 4 ? "additive" : "override"), "Layer snapshot");
        check(layer.at("samples") == report.at("samples") &&
              layer.at("samples").at(0).at("duration") == 1.5, "Missing clip samples");
        ++i;
    }
}

Json sessionReport() {
    bool refused = false;
    try { (void)reporting::observeGame({}, 0, {}, {}); }
    catch (const std::logic_error&) { refused = true; }
    check(refused, "No active game");
    SceneDocument scene;
    scene.sceneId = "test";
    scene.nodes.emplace_back().id = "subject";
    scene.nodes.front().visible = false;
    const std::vector<std::string> errors{"message"};
    auto result = reporting::session(scene, {}, nullptr, {3, 11, 2, errors});
    scene.nodes.clear();
    const auto& node = result.at("nodes").at(0);
    check(node.at("id") == "subject" && node.at("visible") == false && node.at("translation").size() == 3,
          "Scene snapshot");
    check(result.at("scene") == "test" && result.at("levelRevision") == 0 && result.at("fixedSteps") == 0 &&
          result.at("activeScripts") == 0 && result.at("scriptErrors") == Json::array() &&
          result.at("simulationMilliseconds") == 0.0 && result.at("animations") == Json::array(),
          "Inactive services");
    check(result.at("uiDrawCalls") == 3 && result.at("animationFrames") == 11 && result.at("audioStarts") == 2 &&
          result.at("presentationErrors") == Json(errors), "Session totals");
    return result;
}

Json read(const fs::path& path) {
    std::ifstream file(path);
    return Json::parse(file);
}

void publish(const fs::path& root, const Json& data) {
    fs::create_directories(root);
    const auto target = root / fs::u8path(u8"报告 01.json");
    publishText(target, "{}");
    check(read(target) == Json::object(), "First publication");
    publishText(target, data.dump(2));
    check(read(target) == data, "Replacement");
    const auto occupied = root / "occupied";
    fs::create_directory(occupied);
    publishText(occupied / "keep", "{}");
    bool rejected = false;
    try { publishText(occupied, data.dump(2)); }
    catch (const fs::filesystem_error&) { rejected = true; }
    check(rejected && read(occupied / "keep") == Json::object() && read(target) == data,
          "Rejected publication changed an existing output");
    for (const auto& entry : fs::directory_iterator(root))
        check(entry.path() == target || entry.path() == occupied, "Leaked staging directory");
    fs::remove(occupied / "keep");
    fs::remove(occupied);
    fs::remove(target);
    fs::remove(root);
}
} // namespace

int main(int argc, char** argv) {
    if (argc != 2) return 2;
    try {
        layers();
        const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
        publish(fs::u8path(argv[1]) / std::to_string(stamp), sessionReport());
        std::cout << "Verified animation snapshots, runtime reports and failed publication cleanup\n";
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
