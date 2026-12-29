// CPU integration harness. Drive the mounted Canvas through GameUi and the release script host.
#include "app/ProjectRuntimeAssembly.hpp"
#include "runtime/GameRuntime.hpp"
#include "runtime/GameUi.hpp"
#include "runtime/IScriptRuntime.hpp"
#include "runtime/LevelSession.hpp"
#include "ecs/LightingSelector.hpp"
#include "runtime/PresentationRuntime.hpp"
#include "runtime/ProjectSaveStore.hpp"
#include <RmlUi/Core.h>
#include <algorithm>
#include <chrono>
#include <thread>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>

namespace {
using namespace azurerender;
using Json = nlohmann::json;
namespace fs = std::filesystem;

class Layout final : public Rml::RenderInterface {
    Rml::CompiledGeometryHandle CompileGeometry(Rml::Span<const Rml::Vertex>, Rml::Span<const int>) override {
        return 1;
    }
    void RenderGeometry(Rml::CompiledGeometryHandle, Rml::Vector2f, Rml::TextureHandle) override {}
    void ReleaseGeometry(Rml::CompiledGeometryHandle) override {}
    Rml::TextureHandle LoadTexture(Rml::Vector2i& size, const Rml::String& source) override {
        std::ifstream file(fs::u8path(source), std::ios::binary);
        unsigned char bytes[24]{};
        if (!file.read(reinterpret_cast<char*>(bytes), sizeof bytes) || bytes[0] != 137) return 0;
        size = {bytes[18] * 256 + bytes[19], bytes[22] * 256 + bytes[23]};
        return 1;
    }
    Rml::TextureHandle GenerateTexture(Rml::Span<const Rml::byte>, Rml::Vector2i) override { return 1; }
    void ReleaseTexture(Rml::TextureHandle) override {}
    void EnableScissorRegion(bool) override {}
    void SetScissorRegion(Rml::Rectanglei) override {}
};

void require(bool condition, const std::string& message) {
    if (!condition) throw std::runtime_error(message);
}

std::string isolate(Json& data, const std::string& prefix) {
    require(prefix.size() >= 6 && prefix.size() <= 24 && prefix.find("probe-") == 0 &&
            prefix.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789-") == std::string::npos,
            "Expected a dedicated test slot prefix");
    auto scope = [&](Json& obj) {
        if (obj.contains("slot")) obj.at("slot") = prefix + "-" + obj.at("slot").get<std::string>();
    };
    scope(data.at("account"));
    if (data.contains("preferences")) for (auto& field : data.at("preferences").at("fields")) scope(field);
    if (data.contains("journal")) for (auto& field : data.at("journal")) scope(field);
    for (auto& menu : data.at("menus")) if (menu.contains("panel")) scope(menu.at("panel"));
    return data.at("account").at("slot").get<std::string>();
}

Json run(const Json& spec) {
    const auto project = Project::load(fs::u8path(spec.at("project").get<std::string>()));
    const auto table = spec.at("canvas").get<std::string>();
    auto snapshot = Json::parse(std::ifstream(project.resolve(table)));
    const bool launch = spec.contains("stages");
    const auto slot = launch ? snapshot.at("value").at("account").at("slot").get<std::string>()
                             : isolate(snapshot.at("value"), spec.at("prefix").get<std::string>());
    // The full entry path must read exactly the same slot from all documents.
    const auto saves = launch ? std::make_shared<ProjectSaveStore>() : std::make_shared<ProjectSaveStore>(
        fs::u8path(spec.at("saveRoot").get<std::string>()), project.id);
    const auto before = saves->read(slot);
    require(before == spec.at("expected"), "Unexpected initial contents in dedicated probe slot");
    RuntimeLifecycle runtime;
    runtime.start();
    LevelSession levels(project, runtime);
    levels.setAutomaticRefresh(false);
    auto game = application::createGame(runtime, project);
    if (spec.contains("clock")) game->pinLocalDateTime(spec.at("clock").get<std::string>());
    Layout renderer;
    const int width = spec.at("width").get<int>();
    std::vector<std::string> actions;
    std::unique_ptr<GameUi> mounted;
    PresentationRuntime presentation(runtime, levels, false);
    const auto mount = [&](const std::string& expected) {
        const auto uri = presentation.uiDocument();
        require(!uri.empty() && uri == expected, "Unexpected UI document " + uri);
        mounted.reset();
        mounted = std::make_unique<GameUi>(levels.assets().resolveReference(uri),
            fs::u8path(spec.at("font").get<std::string>()), renderer);
        mounted->resize(width, width * 9 / 16, 1.0F);
        mounted->setActionHandler([&](const std::string& action) {
            require(game->input().activate(action), "Unregistered action " + action);
            actions.push_back(action);
        });
    };
    auto scripts = application::scripts(project, runtime, *game, levels.assets());
    scripts->setLevelSession(levels);
    scripts->setAudioTransport(presentation);
    scripts->setSaveStore(saves);
    scripts->setUiProvider([&] { return mounted.get(); });
    scripts->setUiHandler([&](const auto& id, const auto& value) { mounted->setText(id, value); });
    if (!launch) {
        mount(spec.at("document").get<std::string>());
        require(scripts->setPreviewDataset({table, snapshot.dump()}), "Cannot isolate Canvas save slots");
    }
    game->setBeforeStep([&](double dt) { scripts->fixedStep(dt); });
    auto check = [&] {
        if (!scripts->errors().empty()) throw std::runtime_error(scripts->errors().front());
    };
    auto tick = [&] {
        const auto elapsed = game->advance(1.0 / 60.0);
        check();
        presentation.update(elapsed);
        if (launch && !presentation.errors().empty()) throw std::runtime_error(presentation.errors().front());
        mounted->update(elapsed);
    };
    auto activations = Json::array();
    if (launch) {
        const auto& stages = spec.at("stages");
        require(stages.is_array() && !stages.empty(), "No launch sequence");
        const auto start = std::chrono::steady_clock::now();
        for (std::size_t i = 0; i < stages.size(); ++i) {
            const auto& current = stages.at(i);
            const auto reference = levels.currentReference();
            require(current.at("asset") == reference, "Unexpected level " + reference);
            mount(current.at("document").get<std::string>());
            const auto revision = levels.revision();
            Json report{{"asset", reference}, {"document", presentation.uiDocument()}, {"revision", revision}};
            if (i + 1 < stages.size()) {
                const auto next = stages.at(i + 1).at("asset").get<std::string>();
                int frames = 0;
                bool ready = false;
                while (true) {
                    require(++frames <= 18000 && std::chrono::steady_clock::now() - start < std::chrono::seconds(95),
                            "No activation from " + reference + " to " + next);
                    tick();
                    require(scripts->activeCount() > 0, "No loader " + reference);
                    if (levels.poll()) break;
                    require(levels.lastError().empty(), "Preload failed " + levels.lastError());
                    if (!ready && !levels.loading()) ready = levels.preloaded(next);
                    if (levels.loading()) std::this_thread::sleep_for(std::chrono::milliseconds(5));
                }
                require(ready && levels.revision() == revision + 1, "Level committed before readiness " + next);
                report["ready"] = next;
                report["frames"] = frames;
            }
            activations.push_back(std::move(report));
        }
    }
    auto& ui = *mounted;
    tick();
    tick();
    require(scripts->activeCount() > 0, "No active script");
    auto* document = Rml::GetContext(0)->GetDocument(0);
    auto steps = Json::array();
    for (const auto& command : spec.at("steps")) {
        const auto id = command.at("id").get<std::string>();
        auto* element = document->GetElementById(id);
        require(element != nullptr, "Missing UI element " + id);
        actions.clear();
        const auto box = ui.bounds(id);
        const auto operation = command.at("op").get<std::string>();
        Json entry{{"op", operation}, {"id", id}, {"bounds", box}};
        if (operation == "until") {
            const auto& expected = command.at("expect");
            const auto limit = command.at("limit").get<int>();
            require(limit > 0 && limit <= 3600, "Invalid waiting budget");
            for (int i = 0; i <= limit; ++i) {
                if (expected.is_boolean()) entry["value"] = element->IsVisible(true);
                else entry["value"] = ui.text(id);
                if (entry.at("value") == expected) {
                    entry["elapsed"] = i;
                    break;
                }
                if (i != limit) tick();
            }
        } else if (operation == "class") entry["value"] = element->IsClassSet(command.at("name").get<std::string>());
        else if (operation == "visible") entry["value"] = element->IsVisible(true);
        else if (operation == "text") entry["value"] = ui.text(id);
        else if (operation == "input") entry["value"] = ui.formValue(id);
        else if (operation == "click" || operation == "type") {
            const int x = static_cast<int>(box[0] + box[2] / 2);
            const int y = static_cast<int>(box[1] + box[3] / 2);
            require(element->IsVisible(true) && box[2] > 0 && box[3] > 0 && ui.wantsPointer(x, y),
                    "Control unavailable " + id + " " + Json(box).dump());
            ui.pointer(x, y, true);
            ui.pointer(x, y, false);
            if (operation == "type") {
                require(ui.wantsKeyboard(), "Expected focused input " + id);
                const auto bytes = ui.formValue(id).size();
                for (std::size_t i = 0; i < bytes; ++i) {
                    ui.key(262, true);
                    ui.key(262, false);
                }
                for (std::size_t i = 0; i < bytes; ++i) {
                    ui.key(259, true);
                    ui.key(259, false);
                }
                for (const auto& code : command.at("characters")) ui.character(code.get<char32_t>());
                if (command.value("commit", false)) {
                    ui.key(257, true);
                    ui.key(257, false);
                }
            }
        } else if (operation != "wait") throw std::runtime_error("Unexpected operation " + operation);
        const auto frames = command.value("frames", 1);
        require(frames >= 0 && frames <= 3600, "Invalid frame count");
        for (int i = 0; i < frames; ++i) tick();
        if (operation == "type") entry["value"] = ui.formValue(id);
        entry["actions"] = actions;
        if (command.value("sample", false)) {
            const auto& observe = spec.at("observe");
            const auto node = observe.at("actor").get<std::string>();
            const auto* actor = runtime.world().tryGet<game::Animator>(runtime.entity(node));
            const auto* sky = runtime.world().tryGet<ecs::LightingSelector>(
                runtime.entity(observe.at("sky").get<std::string>()));
            require(actor && sky, "Missing mounted actor or lighting selector");
            const auto& poses = presentation.animations();
            const auto pose = std::find_if(poses.begin(), poses.end(), [&](const auto& frame) { return frame.node == node; });
            require(pose != poses.end(), "Missing sampled animation");
            Json record{{"state", actor->state}, {"clip", pose->clip}, {"sky", sky->index}};
            for (const auto& channel : observe.at("channels").items()) {
                const auto entity = runtime.entity(channel.value().get<std::string>());
                const auto* source = runtime.world().tryGet<game::AudioSource>(entity);
                require(source, "Missing audio channel " + channel.key());
                record[channel.key()] = {{"asset", source->asset}, {"playing", presentation.playing(entity)},
                                         {"seconds", presentation.audioPosition(entity)}};
            }
            entry["sample"] = std::move(record);
        }
        if (command.contains("action")) {
            const auto action = command.at("action").get<std::string>();
            require(std::find(actions.begin(), actions.end(), action) != actions.end(),
                    "Missed " + id + " expected " + action + " " + entry.dump());
        }
        if (command.contains("expect")) {
            require(entry.at("value") == command.at("expect"), "Unexpected state " + entry.dump()
                    + " expected " + command.at("expect").dump());
        }
        steps.push_back(std::move(entry));
    }
    const auto active = scripts->activeCount();
    scripts->shutdown();
    check();
    return {{"steps", std::move(steps)}, {"active", active}, {"width", width}, {"slot", slot},
            {"payload", saves->read(slot)}, {"activations", std::move(activations)}};
}
} // namespace

int main() {
    try {
        std::cout << run(nlohmann::json::parse(std::cin)).dump() << '\n';
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
