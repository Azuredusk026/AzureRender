#pragma once

#include "runtime/PresentationRuntime.hpp"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <vector>

namespace marker_checks {

// Reproduce the script's first-idle-channel policy with a sample clock.
// The second cycle includes any tails still playing at the loop boundary.
inline void playback(const nlohmann::json& program) {
    using namespace azurerender;
    const auto voices = program.at("voices").get<int>();
    const double period = program.at("duration").get<double>();
    const auto& marks = program.at("marks");
    if (voices < 1 || voices > 32 || !(period > 0. && period <= 600.) ||
        !marks.is_array() || marks.empty() || marks.size() > 2048)
        throw std::invalid_argument("Expected bounded marker voices, duration and cue list");
    double previous = 0;
    for (const auto& mark : marks) {
        const auto time = mark.at(0).get<double>();
        if (!(time >= previous && time <= period) || mark.at(1).get<std::string>().rfind("assets:/",0) != 0)
            throw std::invalid_argument("Expected ordered local audio markers");
        previous = time;
    }

    AssetDatabase assets(Project::load(std::filesystem::u8path(program.at("project").get<std::string>())));
    RuntimeLifecycle runtime;
    SceneDocument scene;
    for (int i = 0; i < voices; ++i) scene.nodes.emplace_back().id = "marker-" + std::to_string(i);
    runtime.loadScene(scene);
    runtime.start();
    std::vector<ecs::Entity> pool;
    for (const auto& node : scene.nodes) {
        const auto id = runtime.entity(node.id);
        pool.push_back(id);
        runtime.world().addComponent(id,game::AudioSource{"",false,false,.25F,false});
    }
    PresentationRuntime player(runtime,assets,false);
    auto advance = [&](double time) {
        const auto target = static_cast<std::uint64_t>(std::llround(time * 48000.));
        while (player.offlineMixedFrames() < target) {
            const auto before = player.offlineMixedFrames();
            const auto count = std::min<std::uint64_t>(target - before, 12000);
            player.update(double(count) / 48000.);
            if (player.offlineMixedFrames() != before + count) throw std::runtime_error("Marker clock drift");
        }
    };
    const auto playing = [&](ecs::Entity id) { return player.playing(id); };
    std::size_t peak = 0;
    for (int cycle = 0; cycle < 2; ++cycle) {
        for (const auto& mark : marks) {
            advance(cycle * period + mark.at(0).get<double>());
            const auto idle = std::find_if_not(pool.begin(),pool.end(),playing);
            if (idle == pool.end()) throw std::runtime_error("No idle voice at " + mark.at(0).dump());
            auto& source = *runtime.world().tryGet<game::AudioSource>(*idle);
            source.asset = mark.at(1).get<std::string>();
            source.enabled = true;
            player.play(*idle);
            if (!playing(*idle)) throw std::runtime_error("Marker failed to start");
            peak = std::max(peak,std::size_t(std::count_if(pool.begin(),pool.end(),playing)));
        }
    }
    advance(2. * period);
    if (player.audioStarts() != 2 * marks.size() || !player.errors().empty() || !(player.mixedEnergy() > 0.))
        throw std::runtime_error("Missing or silent marker playback");
    for (const auto id : pool) {
        player.stop(id);
        runtime.world().tryGet<game::AudioSource>(id)->enabled = false;
    }
    const auto frames = player.offlineMixedFrames();
    // Drain any buffered samples, then require silence.
    player.update(.05);
    const auto energy = player.mixedEnergy();
    player.update(.1);
    if (player.mixedEnergy() != energy || std::any_of(pool.begin(),pool.end(),playing) || !player.errors().empty())
        throw std::runtime_error("Marker voice survived shutdown");
    std::cout << nlohmann::json{{"starts",player.audioStarts()},{"peakVoices",peak},{"frames",frames},
        {"voices",voices},{"cycles",2},{"silentAfterStop",true}}.dump() << '\n';
}

} // namespace marker_checks
