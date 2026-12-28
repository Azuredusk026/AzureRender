#pragma once
#include "runtime/AudioVoiceProcessor.hpp"
#include "runtime/PresentationRuntime.hpp"
#include "ecs/AudioMix.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <iostream>
#include <limits>
#include <stdexcept>

namespace voice_checks {
using namespace azurerender;
inline void require(bool ok, const char* why) {
    if (!ok) throw std::runtime_error(why);
}

inline void filters() {
    AudioVoiceProcessor processor(2, 48000);
    std::array<float, 4800> samples{};
    for (std::size_t i = 0; i < samples.size(); i += 2)
        samples[i] = (i % 4) ? -.5F : .5F;
    const auto original = samples;
    processor.process(samples.data(), samples.size() / 2);
    require(samples == original && processor.envelope() == 0, "Bypass must preserve every sample");
    processor.configure(800, 0, true);
    processor.process(samples.data(), samples.size() / 2);
    for (std::size_t i = 0; i < samples.size(); i += 2) {
        require(std::abs(samples[i]) < .06F, "Low pass failed to attenuate alternating input");
        require(samples[i+1] == 0, "Low pass leaked between channels");
    }
    processor.configure(0, 320, true);
    processor.restart();
    require(processor.envelope() == 0, "New play must not publish the previous meter reading");
    samples.fill(.5F);
    processor.process(samples.data(), samples.size() / 2);
    require(samples[0] > .4F && std::abs(samples.back()) < .0001F, "High pass failed to remove DC");
    processor.configure(0, 0, true);
    processor.restart();
    samples = original;
    processor.process(samples.data(), samples.size() / 2);
    const float signal = processor.envelope();
    require(samples == original && signal > .33F && signal < .36F, "Meter must read per-channel RMS before gain");
    samples.fill(0.F);
    processor.process(samples.data(), samples.size() / 2);
    require(processor.envelope() > 0 && processor.envelope() < signal, "Envelope release must be smooth");
    processor.configure(0, 0, false);
    require(processor.envelope() == 0, "Disabled meter must read zero");
}

inline void playback(const std::filesystem::path& file) {
    AudioRuntime audio(false);
    const auto first = audio.load(file, true, 0.F);
    const auto second = audio.load(file, true, .2F);
    for (float bad : {.24F, 4.1F, std::numeric_limits<float>::quiet_NaN()}) {
        bool rejected = false;
        try { audio.setVoice(first, {bad}); } catch (const std::invalid_argument&) { rejected = true; }
        require(rejected, "Invalid pitch accepted");
    }
    audio.setVoice(first, {.5F, 0, 0, true});
    audio.play(first);
    audio.play(second);
    const double span = std::min(.2, .30 * audio.description(first).duration);
    require(span > .025, "Need a longer local signal for the pitch comparison");
    audio.mix(static_cast<std::uint32_t>(48000 * span));
    const auto slow = double(audio.position(first)), normal = double(audio.position(second));
    require(std::abs(slow - normal * .5) < 288, "Per-source pitch affected the wrong cursor");
    require(audio.envelope(second) == 0, "Unmetered source must not publish amplitude");
    audio.setVoice(first, {1.25F, 3200, 200, true});
    float peak = 0.F;
    for (unsigned i = 0; i < 80; ++i) {
        const auto block = audio.mix(800);
        require(std::all_of(block.begin(), block.end(), [](float v) { return std::isfinite(v); }),
                "Nonfinite filtered PCM");
        peak = std::max(peak, audio.envelope(first));
    }
    require(peak > .0001F && peak <= 1.F, "A muted voice must retain a pre-gain envelope");
    audio.setPaused(first, true);
    audio.mix(800);
    require(audio.envelope(first) == 0 && audio.playing(second), "Per-track pause did not isolate the meter");
    audio.setPaused(first, false);
    audio.play(first);
    require(audio.envelope(first) == 0, "Retrigger leaked the previous envelope");
    audio.stop(first);
    require(audio.envelope(first) == 0, "Stopped voice retained an envelope");
    std::cout << "Voice source frames half/full=" << slow << "/" << normal << " muted peak=" << peak << '\n';
}

inline void reflected(AssetDatabase& assets) {
    using Json = nlohmann::json;
    RuntimeLifecycle runtime;
    SceneDocument scene;
    scene.nodes.emplace_back().id = "dialogue";
    runtime.loadScene(scene);
    runtime.start();
    const auto speaker = runtime.entity("dialogue");
    runtime.world().addComponent(speaker, game::AudioSource{"assets:/portal.wav", true, false, 1.F, true});
    const auto& registry = runtimeComponentRegistry();
    constexpr auto mixType = "azure.audio-mix";
    const Json invalid{{"pitch",.1}, {"lowPassHz",20001}, {"highPassHz",-2}, {"meter",3}};
    for (const auto& bad : invalid.items()) {
        bool rejected = false;
        try { registry.validateWrite(mixType, bad.key(), bad.value()); }
        catch (const std::exception&) { rejected = true; }
        require(rejected, "Out of range mix component value accepted");
    }
    registry.install(mixType, runtime.world(), speaker, Json{{"type",mixType},{"version",1U},
        {"data",{{"meter",true},{"pitch",.75},{"lowPassHz",3600},{"highPassHz",150},{"muted",true}}}});
    auto& mix = *runtime.world().tryGet<game::AudioMix>(speaker);
    PresentationRuntime presentation(runtime, assets, false);
    presentation.play(speaker);
    presentation.update(.10);
    require(presentation.mixedEnergy() == 0 && presentation.audioEnvelope(speaker) > 0,
            "Muted dialogue lost pre-gain metering");
    mix.pitch = 1.2F;
    mix.lowPassHz = 0;
    mix.muted = false;
    presentation.update(.05);
    require(presentation.mixedEnergy() > 0 && presentation.audioStarts() == 1,
            "Live controls must not restart a sound");
    mix.meter = false;
    presentation.update(0);
    require(presentation.audioEnvelope(speaker) == 0, "Meter stayed active after disabling");
}
} // namespace voice_checks
