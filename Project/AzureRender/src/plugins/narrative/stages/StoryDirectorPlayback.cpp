#include "StoryDirectorPlayback.hpp"
#include "StoryAsset.hpp"
#include "runtime/AssetDatabase.hpp"
#include "runtime/RuntimeLifecycle.hpp"
#include "runtime/StoryDirector.hpp"
#include <algorithm>
#include <map>

namespace azurerender::narrative {
using Json = nlohmann::json;

StoryDirectorPlayback::StoryDirectorPlayback(const AssetDatabase& assets) : assets_(assets) {}
StoryDirectorPlayback::StoryDirectorPlayback(const AssetDatabase& assets, Preview preview)
    : assets_(assets), preview_(std::move(preview)) {}

void StoryDirectorPlayback::onMount(RuntimeLifecycle& runtime) { onSceneChanged(runtime); }

void StoryDirectorPlayback::onSceneChanged(RuntimeLifecycle& runtime) {
    if (revision_ == runtime.sceneRevision()) return;
    instances_.clear();
    error_.clear();
    revision_ = runtime.sceneRevision();
    if (preview_) {
        const auto& start = *preview_;
        NarrativeExecutor player(start.program,start.node);
        player.tick(start.seconds);
        instances_.push_back({{},start.director,start.asset,std::move(player)});
        preview_.reset();
        return;
    }
    auto& world = runtime.world();
    const auto* directors = world.findComponentArray<game::StoryDirector>();
    if (!directors) return;
    std::map<std::string,Program> programs;
    for (auto entity : directors->entities()) {
        const auto& settings = *directors->tryGet(entity);
        if (!settings.enabled || !settings.playOnAwake || settings.storyAsset.empty()) continue;
        const auto id = runtime.nodeId(entity);
        try {
            const auto& record = story::storyRecord(assets_,settings.storyAsset);
            auto& program = programs[record.id];
            if (!program) program = story::loadAsset(assets_,record.id);
            instances_.push_back({world.handle(entity),id,record.id,NarrativeExecutor(program,settings.entryNode)});
        } catch (const std::exception& failure) {
            if (error_.empty()) error_ = id + " — " + failure.what();
        }
    }
}

void StoryDirectorPlayback::onStepBegin(RuntimeLifecycle& runtime, double dt) {
    auto& world = runtime.world();
    instances_.erase(std::remove_if(instances_.begin(),instances_.end(),[&](const Instance& run) {
        if (!run.owner.generation) return false;
        if (!world.valid(run.owner)) return true;
        const auto* director = world.tryGet<game::StoryDirector>(run.owner.entity);
        return !director || !director->enabled;
    }),instances_.end());
    for (auto& run : instances_) {
        auto& player = run.player;
        if (player.finished() || run.failed) continue;
        try {
            if (const auto action = player.request()) {
                // Wait follows the simulation clock, including pause and step.
                run.waiting += dt;
                if (run.waiting >= action->parameters.at("seconds").get<double>()) {
                    player.complete(*action,"done",Json::object());
                    run.waiting = 0.;
                }
            } else player.tick(dt);
        } catch (const std::exception& error) { fail(run,error); }
    }
}

void StoryDirectorPlayback::fail(Instance& run, const std::exception& error) {
    run.failed = true;
    if (error_.empty()) error_ = (run.director.empty() ? run.asset : run.director) + " — " + error.what();
}

StoryDirectorPlayback::Instance* StoryDirectorPlayback::foreground() {
    for (auto& run : instances_) if (!run.failed && !run.player.finished()) return &run;
    return nullptr;
}

const NarrativeExecutor* StoryDirectorPlayback::active() const {
    for (const auto& run : instances_) if (!run.failed && !run.player.finished()) return &run.player;
    return nullptr;
}

void StoryDirectorPlayback::advance(const std::string& choice) {
    auto* run = foreground();
    if (!run || !run->player.canAdvance()) throw std::logic_error("The story is not accepting input.");
    try { run->player.advance(choice); }
    catch (const std::exception& error) { fail(*run,error); }
}

Json StoryDirectorPlayback::status() const {
    Json rows = Json::array();
    for (const auto& run : instances_) {
        const auto& player = run.player;
        rows.push_back({{"director",run.director},{"asset",run.asset},{"node",player.current().id},
                        {"seconds",player.cursor().seconds},{"waiting",bool(player.request())},
                        {"finished",player.finished()},{"failed",run.failed}});
    }
    return {{"playing",active()!=nullptr},{"instances",std::move(rows)},{"error",error_}};
}
} // namespace azurerender::narrative
