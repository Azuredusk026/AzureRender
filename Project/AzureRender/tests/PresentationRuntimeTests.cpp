#include "runtime/PresentationRuntime.hpp"
#include "runtime/LevelSession.hpp"
#include "ecs/AudioMix.hpp"
#include "AudioVoiceChecks.hpp"
#include "AudioMarkerChecks.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <numeric>
#include <optional>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <thread>
using namespace azurerender;
void check(bool condition,const char* message){if(!condition)throw std::runtime_error(message);}

void checkEventLoadClock(AssetDatabase& assets) {
    RuntimeLifecycle runtime;
    SceneDocument scene;
    scene.nodes.emplace_back().id = "zero";
    scene.nodes.emplace_back().id = "offset";
    runtime.loadScene(scene);
    runtime.start();
    const auto zero = runtime.entity("zero");
    const auto offset = runtime.entity("offset");
    game::Animator animator{"assets:/motion-events.json", "idle"};
    runtime.world().addComponent(zero, animator);
    animator.startTime = .25F;
    runtime.world().addComponent(offset, animator);

    PresentationRuntime presentation(runtime, assets, false);
    const auto expect = [&](ecs::Entity entity, std::initializer_list<const char*> names) {
        const auto events = presentation.takeAnimationEvents(entity);
        check(events.size() == names.size(), "Unexpected event count after loading animation clock");
        std::size_t i = 0;
        for (const auto name : names)
            check(events[i++][0] == name, "Unexpected event order after loading animation clock");
    };
    presentation.update(0);
    expect(zero, {"start"});
    expect(offset, {});
    presentation.update(.25);
    expect(zero, {"load"});
    expect(offset, {"later"});
    presentation.update(.75);
    expect(zero, {"later","end","start"});
    expect(offset, {"end","start","load"});
    expect(offset, {});
}

void checkAudioGainFade(AssetDatabase& assets) {
    const auto& registry = runtimeComponentRegistry();
    constexpr auto type = "azure.audio-source";
    constexpr auto first = "assets:/music/original-room-01.wav";
    constexpr auto second = "assets:/music/original-room-02.wav";

    RuntimeLifecycle runtime;
    SceneDocument scene;
    scene.nodes.emplace_back().id = "gain-probe";
    runtime.loadScene(scene);
    runtime.start();
    const auto entity = runtime.entity("gain-probe");
    auto component = Json{{"type", type}, {"version", 1U},
        {"data", {{"asset", first}, {"loop", true}, {"volume", .6F}}}};
    registry.install(type, runtime.world(), entity, component);
    const auto legacy = registry.encode(type, runtime.world(), entity);
    check(legacy.at("data").value("gainFadeMs", -1) == 0, "Legacy audio must default to immediate gain");
    for (const auto& invalid : {Json(-1), Json(10001), Json(2.5), Json("200")}) {
        bool rejected = false;
        try { registry.validateWrite(type, "gainFadeMs", invalid); }
        catch (const std::exception&) { rejected = true; }
        check(rejected, "Gain fade must reject invalid durations");
    }
    registry.validateWrite(type, "gainFadeMs", 10000);
    component["data"]["gainFadeMs"] = 200;
    registry.install(type, runtime.world(), entity, component);
    const auto saved = registry.encode(type, runtime.world(), entity).dump();
    registry.remove(type, runtime.world(), entity);
    registry.install(type, runtime.world(), entity, Json::parse(saved));
    check(registry.encode(type, runtime.world(), entity).at("data").at("gainFadeMs") == 200,
        "Audio gain fade must persist across save and reopen");
    auto& source = *runtime.world().tryGet<game::AudioSource>(entity);

    PresentationRuntime presentation(runtime, assets, false);
    AudioRuntime reference(false);
    auto referenceHandle = reference.load(assets.resolveReference(first), true, 1);
    reference.play(referenceHandle);
    presentation.play(entity);
    const auto measure = [&]() {
        const auto before = presentation.mixedEnergy();
        presentation.update(.05);
        const auto samples = reference.mix(2400);
        const auto referenceEnergy = std::inner_product(samples.begin(), samples.end(), samples.begin(), 0.0);
        check(referenceEnergy > 0, "Reference audio window must have energy");
        return std::sqrt((presentation.mixedEnergy() - before) / referenceEnergy);
    };
    check(std::abs(measure() - .6) < .01, "Source must start at its restored gain");
    source.volume = 0;
    const auto falling = measure();
    check(falling > .44 && falling < .61, "Gain must fade out over PCM frames");
    const auto cursor = presentation.audioPosition(entity);
    const auto energy = presentation.mixedEnergy();
    presentation.pause(entity, true);
    presentation.update(.25);
    check(presentation.audioPosition(entity) == cursor && presentation.mixedEnergy() == energy,
        "Pausing must freeze the gain fade and cursor");
    presentation.pause(entity, false);
    const auto resumed = measure();
    check(resumed > .29 && resumed < .46 && resumed < falling, "Resuming must continue the same fade");
    source.volume = .75F;
    const auto reversed = measure();
    check(reversed > .29 && reversed < .43, "Reversing must begin at the current gain");
    check(presentation.audioStarts() == 1, "Gain changes must preserve the playback instance");

    source.asset = second;
    presentation.play(entity);
    reference.release(referenceHandle);
    referenceHandle = reference.load(assets.resolveReference(second), true, 1);
    reference.play(referenceHandle);
    check(std::abs(measure() - .75) < .01, "Replacement must start at the configured target gain");
    check(presentation.audioStarts() == 2 && presentation.soundCount() == 1, "Replacement must release the old source");
    constexpr auto mixType = "azure.audio-mix";
    for (const auto* field : {"master", "gain"}) {
        for (const auto& invalid : {Json(-.1), Json(1.01), Json("0.5")}) {
            bool rejected = false;
            try { registry.validateWrite(mixType, field, invalid); }
            catch (const std::exception&) { rejected = true; }
            check(rejected, "Mix controls must be normalised gains");
        }
    }
    registry.install(mixType, runtime.world(), entity, Json{{"type", mixType}, {"version", 1U},
        {"data", {{"master", .5}, {"gain", .4}}}});
    auto& mix = *runtime.world().tryGet<game::AudioMix>(entity);
    check(!mix.muted, "Omitting mute must leave the source audible");
    const auto fading = measure();
    check(fading > .57 && fading < .75, "Bus changes must use the source fade time");
    for (int i = 0; i < 3; ++i) measure();
    check(std::abs(measure() - .15) < .01 && source.volume == .75F, "Independent gains must multiply");
    source.gainFadeMs = 0;
    const auto position = presentation.audioPosition(entity);
    mix.muted = true;
    check(measure() == 0 && presentation.audioPosition(entity) > position, "Muting must not pause playback");
    source.volume = .5F;
    check(measure() == 0 && presentation.playing(entity), "Source changes must respect mute");
    const auto savedMix = registry.encode(mixType, runtime.world(), entity);
    registry.remove(mixType, runtime.world(), entity);
    check(std::abs(measure() - .5) < .01, "Removing a mix must restore the source gain");
    registry.install(mixType, runtime.world(), entity, Json::parse(savedMix.dump()));
    check(measure() == 0, "Reopening must preserve mute");
    runtime.world().tryGet<game::AudioMix>(entity)->muted = false;
    check(std::abs(measure() - .1) < .01 && presentation.audioStarts() == 2,
        "Unmute must pick up the current gain without a second play");
    source.asset = first;
    presentation.play(entity);
    reference.release(referenceHandle);
    referenceHandle = reference.load(assets.resolveReference(first), true, 1);
    reference.play(referenceHandle);
    check(std::abs(measure() - .1) < .01 && presentation.audioStarts() == 3,
        "Asset replacement must start at the current mix gain");
    const auto duration = reference.description(referenceHandle).duration;
    for (double elapsed = .05; elapsed <= duration + .25; elapsed += .25) presentation.update(.25);
    check(presentation.playing(entity) && presentation.audioPosition(entity) < 1, "The original loop must wrap");
}

void checkAudioCrossfade(AssetDatabase& assets, bool withCue) {
    constexpr auto firstAsset = "assets:/music/original-room-01.wav";
    constexpr auto secondAsset = "assets:/music/original-room-02.wav";
    constexpr auto cueAsset = "assets:/cues/timer-start.wav";
    constexpr float musicGain = .6F;
    constexpr float cueGain = .3F;
    constexpr std::uint32_t frames = 2400;
    constexpr double seconds = static_cast<double>(frames) / 48000;

    RuntimeLifecycle runtime;
    SceneDocument scene;
    scene.nodes.emplace_back().id = "fade-first";
    scene.nodes.emplace_back().id = "fade-second";
    scene.nodes.emplace_back().id = "fade-cue";
    runtime.loadScene(scene);
    runtime.start();
    auto& world = runtime.world();
    const auto first = runtime.entity("fade-first");
    const auto second = runtime.entity("fade-second");
    const auto cue = runtime.entity("fade-cue");
    world.addComponent(first, game::AudioSource{firstAsset, true, false, musicGain, true, 200});
    world.addComponent(second, game::AudioSource{secondAsset, true, false, 0, true, 200});
    if (withCue) world.addComponent(cue, game::AudioSource{cueAsset, false, false, cueGain, true});
    auto& firstSource = *world.tryGet<game::AudioSource>(first);
    auto& secondSource = *world.tryGet<game::AudioSource>(second);

    PresentationRuntime presentation(runtime, assets, false);
    AudioRuntime rawFirst(false);
    AudioRuntime rawSecond(false);
    AudioRuntime rawCue(false);
    rawFirst.play(rawFirst.load(assets.resolveReference(firstAsset), true, 1));
    presentation.play(first);
    double cueEnergy = 0;
    const auto compareMix = [&](float beginSecond, float endSecond, const char* message) {
        const double before = presentation.mixedEnergy();
        presentation.update(seconds);
        const auto a = rawFirst.mix(frames);
        const auto b = rawSecond.mix(frames);
        const auto c = rawCue.mix(frames);
        double expected = 0;
        for (std::size_t i = 0; i < a.size(); ++i) {
            const float fraction = static_cast<float>(i / 2) / frames;
            const float gain = beginSecond + (endSecond - beginSecond) * fraction;
            const double sample = (musicGain - gain) * a[i] + gain * b[i] + cueGain * c[i];
            expected += sample * sample;
            cueEnergy += c[i] * c[i];
        }
        const double actual = presentation.mixedEnergy() - before;
        if (expected <= 0 || std::abs(actual - expected) > expected * .01)
            throw std::runtime_error(std::string(message) + " (actual " +
                                     std::to_string(actual) + ", expected " + std::to_string(expected) + ")");
    };
    compareMix(0, 0, "The first source must play at the configured gain before a switch");
    presentation.play(second);
    rawSecond.play(rawSecond.load(assets.resolveReference(secondAsset), true, 1));
    if (withCue) {
        presentation.play(cue);
        rawCue.play(rawCue.load(assets.resolveReference(cueAsset), false, 1));
    }
    firstSource.volume = 0;
    secondSource.volume = musicGain;
    compareMix(0, .15F, "The first crossfade window must contain both sources");
    compareMix(.15F, .3F, "Both gain ramps must advance with the mix");
    if (withCue) {
        compareMix(.3F, .45F, "The independent cue must keep its gain through the fade");
        compareMix(.45F, musicGain, "The second loop must reach the configured gain");
        compareMix(musicGain, musicGain, "The outgoing loop must be silent at the endpoint");
        check(cueEnergy > 0 && presentation.audioStarts() == 3 && !presentation.playing(cue),
              "The independent cue must play once and finish");
        return;
    }

    presentation.pause(first, true);
    presentation.pause(second, true);
    const auto firstCursor = presentation.audioPosition(first);
    const auto secondCursor = presentation.audioPosition(second);
    const auto energy = presentation.mixedEnergy();
    presentation.update(.2);
    check(firstCursor > 0 && secondCursor > 0 && presentation.audioPosition(first) == firstCursor
          && presentation.audioPosition(second) == secondCursor && presentation.mixedEnergy() == energy,
          "Pausing both voices must freeze both cursors and the mix");
    presentation.pause(first, false);
    presentation.pause(second, false);
    firstSource.volume = musicGain;
    secondSource.volume = 0;
    compareMix(.3F, .225F, "Reversal must begin at both current gains");
    compareMix(.225F, .15F, "Reversal must advance without restarting either source");
    compareMix(.15F, .075F, "The reversed ramp must advance on both sources");
    compareMix(.075F, 0, "Reversal must reach the original gain");
    check(presentation.audioStarts() == 2 && presentation.audioPosition(first) > firstCursor
          && presentation.audioPosition(second) > secondCursor, "The crossfade must preserve both playback instances");

    secondSource.asset = "assets:/music/unavailable-crossfade-track.wav";
    bool rejected = false;
    try { presentation.play(second); }
    catch (const std::runtime_error&) { rejected = true; }
    check(rejected && presentation.audioStarts() == 2 && presentation.soundCount() == 1
          && presentation.playing(first) && !presentation.playing(second),
          "An unavailable destination must leave the current source playing");
    compareMix(0, 0, "An unavailable destination must preserve the original audible mix");
}

void checkIndependentTracks(const std::array<std::filesystem::path, 6>& files) {
    // One shared file, six different cursors. Each reference mixes exactly one
    // source, so the sum must match the multi-source stereo buffer sample by sample.
    constexpr std::size_t music = 0, rain = 1, birds = 2, wind = 3, voice = 4, cue = 5, count = 6;
    AudioRuntime bus(false);
    std::array<std::unique_ptr<AudioRuntime>, count> solo;
    std::array<AudioRuntime::Handle, count> handles{}, single{};
    std::array<float, count> gains{.13F,.11F,.09F,.07F,.05F,.03F};
    for (std::size_t i = 0; i < count; ++i) {
        const auto& path = files[i];
        solo[i] = std::make_unique<AudioRuntime>(false);
        handles[i] = bus.load(path, i < voice, gains[i]);
        single[i] = solo[i]->load(path, i < voice, 1);
        const auto info = bus.description(handles[i]);
        // Cross every loop boundary and finish both one-shots in the short test.
        const double tail = .20 - static_cast<double>(i) / 64.;
        const double offset = std::max(0., info.duration - tail);
        std::cout << "Track " << i << ": " << info.sampleRate << " Hz, " << info.channels
                  << " channels, streaming=" << info.streaming << ", offset=" << offset << '\n';
        bus.play(handles[i], offset);
        solo[i]->play(single[i], offset);
    }
    double peak = 0;
    std::uint64_t frames = 0;
    auto compare = [&](std::uint32_t n) {
        const auto output = bus.mix(n);
        std::vector<double> expected(n * 2);
        for (std::size_t i = 0; i < count; ++i) {
            const auto buffer = solo[i]->mix(n);
            check(bus.position(handles[i]) == solo[i]->position(single[i]), "Track cursor interference");
            check(bus.playing(handles[i]) == solo[i]->playing(single[i]), "Track transport interference");
            for (std::size_t k = 0; k < buffer.size(); ++k) expected[k] += gains[i] * buffer[k];
        }
        check(output.size() == expected.size(), "Stereo mix width");
        double energy = 0;
        for (std::size_t k = 0; k < output.size(); ++k) {
            check(std::isfinite(output[k]), "Nonfinite mixed sample");
            peak = std::max(peak, std::abs(output[k] - expected[k]));
            energy += output[k] * output[k];
        }
        check(peak < 2e-6 && energy > 1e-5, "Independent track gains must add exactly once");
        frames += n;
    };
    compare(1001);
    const auto before = bus.position(handles[birds]);
    const auto rainBefore = bus.position(handles[rain]);
    bus.setPaused(handles[birds], true);
    solo[birds]->setPaused(single[birds], true);
    bus.setVolume(handles[rain], gains[rain] = 0);
    bus.setVolume(handles[wind], gains[wind] = .17F);
    compare(2131);
    check(bus.position(handles[birds]) == before && bus.position(handles[rain]) != rainBefore,
          "Pause freezes one track while muted loops keep running");
    bus.pauseAll(true);
    const auto frozen = bus.position(handles[music]);
    const auto silence = bus.mix(609);
    check(bus.position(handles[music]) == frozen &&
          std::all_of(silence.begin(), silence.end(), [](float s) { return s == 0; }), "Global pause");
    bus.pauseAll(false);
    compare(509);
    check(!bus.playing(handles[birds]), "A local pause survives a transport pause");
    bus.setPaused(handles[birds], false);
    solo[birds]->setPaused(single[birds], false);
    bus.setVolume(handles[rain], gains[rain] = .2F);
    for (int i = 0; i < 12; ++i) compare(997);
    check(!bus.playing(handles[voice]) && !bus.playing(handles[cue]), "Voice and effects finish independently");
    bus.play(handles[cue]);
    solo[cue]->play(single[cue]);
    compare(823);
    check(!bus.playing(handles[voice]) && bus.playing(handles[cue]), "Retrigger only the effect");
    for (int i = 0; i < 120; ++i) compare(1379);
    for (std::size_t i = music; i < voice; ++i) check(bus.playing(handles[i]), "Loop continuity");
    std::cout << "Six concurrent tracks at 48 kHz, " << frames << " frames, peak error " << peak << '\n';
}

void checkFractionalMixClock(AssetDatabase& assets) {
    RuntimeLifecycle runtime;
    SceneDocument scene;
    scene.nodes.emplace_back().id = "clock";
    runtime.loadScene(scene);
    runtime.start();
    const auto clock = runtime.entity("clock");
    runtime.world().addComponent(clock, game::AudioSource{"assets:/portal.wav", true, true, .3F, true});
    PresentationRuntime presentation(runtime, assets, false);
    for (int i = 0; i < 90; ++i) presentation.update(1. / 144);
    AudioRuntime reference(false);
    reference.play(reference.load(assets.resolveReference("assets:/portal.wav"), true, .3F));
    double expected = 0;
    for (const auto s : reference.mix(30000)) expected += s * s;
    check(presentation.offlineMixedFrames() == 30000 && std::abs(presentation.mixedEnergy() - expected) < 1e-5,
          "Offline clock and energy must match 30000 frames after 90 ticks at 144 Hz");
    presentation.update(.4 / 48000);
    runtime.pause();
    presentation.update(.2);
    check(presentation.offlineMixedFrames() == 30000, "Paused time must not accumulate");
    runtime.resume();
    presentation.update(.4 / 48000);
    check(presentation.offlineMixedFrames() == 30001, "Subsample carry must survive a pause");
    presentation.update(1);
    check(presentation.offlineMixedFrames() == 42001, "The offline catch-up limit is per tick");
    std::cout << "144 Hz offline clock and energy matched 30000 frames, pause and catch-up passed\n";
}

// Optional local publisher check. Read a bounded amount of audio per unique
// payload. Emit only metadata and numeric peaks, including silent previews.
void probeTracks(const nlohmann::json& list) {
    check(list.is_array() && !list.empty() && list.size()<=4096,"Expected 1 to 4096 local audio paths");
    AudioRuntime audio(false);
    for (std::size_t i=0; i<list.size(); ++i) {
        const auto path = std::filesystem::u8path(list.at(i).get<std::string>());
        const auto handle = audio.load(path,false,.5F);
        const auto info = audio.description(handle);
        check(info.sampleRate && info.channels && info.duration>0 && std::isfinite(info.duration),
              "Invalid local audio description");
        float peak=0;
        unsigned windows=0;
        for (double fraction : {0.,.32,.64,.86}) {
            audio.play(handle,info.duration*fraction);
            const auto samples = audio.mix(12000);
            check(samples.size()==24000,"Expected a stereo quarter-second window");
            for (float sample : samples) {
                check(std::isfinite(sample),"Nonfinite sample from local audio");
                peak=std::max(peak,std::abs(sample));
            }
            ++windows;
            if (peak>1.e-6F || info.duration<=.25) break;
        }
        audio.release(handle);
        check(!audio.playing(handle),"Released local source still active");
        std::cout << nlohmann::json{{"index",i},{"duration",info.duration},{"sampleRate",info.sampleRate},
            {"channels",info.channels},{"streaming",info.streaming},{"windows",windows},{"peak",peak}}.dump()
            << '\n';
        if ((i+1)%64==0) std::cout.flush();
    }
}

int main(int argc,char** argv){
 if(argc==3 && (std::string(argv[1])=="--mix-tracks" || std::string(argv[1])=="--probe-tracks" ||
                std::string(argv[1])=="--mix-markers")){
  try {
    std::ifstream input(std::filesystem::u8path(argv[2]));
    const auto list = nlohmann::json::parse(input);
    if (std::string(argv[1])=="--mix-markers") {
        marker_checks::playback(list);
        return 0;
    }
    if (std::string(argv[1])=="--probe-tracks") {
        probeTracks(list);
        return 0;
    }
    std::array<std::filesystem::path, 6> files;
    check(list.is_array() && list.size() == files.size(), "Expected six local test sources");
    for (std::size_t i = 0; i < files.size(); ++i)
        files[i] = std::filesystem::u8path(list.at(i).get<std::string>());
    checkIndependentTracks(files);
    voice_checks::playback(files[0]);
    voice_checks::playback(files[4]);
    return 0;
  } catch(const std::exception& e) { std::cerr << e.what() << '\n'; return 1; }
 }
 if(argc!=2)return 2;
 try{
  const auto engine=std::filesystem::path(argv[1]).parent_path().parent_path().parent_path();
  AssetDatabase roomAssets(Project::load(engine / "examples/npr-room/project.azureproject"));
  checkAudioGainFade(roomAssets);
  checkAudioCrossfade(roomAssets, false);
  checkAudioCrossfade(roomAssets, true);
  std::cout << "Two-source crossfade, reversal, failure fallback and independent cue passed\n";
  const auto graph=AnimationStateMachine::parse({{"schemaVersion",2},{"initial","idle"},
      {"states",{{{"name","idle"},{"clip",0}}}},{"transitions",nlohmann::json::array()},
      {"locomotion",{{"schemaVersion",1},{"samples",{
          {{"clip",0},{"speed",0},{"duration",2}},{{"clip",1},{"speed",1},{"duration",1}}}}}}});
  check(graph.locomotionProfile().has_value(),"Version two graph exposes its validated locomotion profile");
  for(int kind=0;kind<2;++kind){
      nlohmann::json invalid={{"schemaVersion",kind==0?1:3},{"initial","idle"},
          {"states",{{{"name","idle"},{"clip",0}}}},{"transitions",nlohmann::json::array()},
          {"locomotion",{{"schemaVersion",1},{"samples",{
              {{"clip",0},{"speed",0},{"duration",2}},{{"clip",1},{"speed",1},{"duration",1}}}}}}};
      bool rejected=false;try{(void)AnimationStateMachine::parse(invalid);}catch(const std::exception&){rejected=true;}
      check(rejected,"Version one locomotion extensions and unsupported graph versions must reject");
  }
  RuntimeLifecycle runtime;LevelSession levels(Project::load(argv[1]),runtime);runtime.start();
  std::array<std::filesystem::path,6> inputs;
  inputs.fill(levels.assets().resolveReference("assets:/portal.wav"));
  checkIndependentTracks(inputs);
  voice_checks::filters();
  voice_checks::playback(inputs[0]);
  voice_checks::reflected(levels.assets());
  checkFractionalMixClock(levels.assets());
  checkEventLoadClock(levels.assets());
  AudioRuntime mixer(false);
  const auto handle=mixer.load(levels.assets().resolveReference("assets:/portal.wav"),true,0.5F);
  mixer.play(handle);
  mixer.mix(512);
  const auto cursor=mixer.position(handle);
  check(cursor>0,"The mixer must advance a playing source");
  mixer.setPaused(handle,true);
  mixer.pauseAll(true);mixer.pauseAll(false);
  mixer.setVolume(handle,0.25F);
  const auto silent=mixer.mix(512);
  check(mixer.position(handle)==cursor && std::all_of(silent.begin(),silent.end(),[](float v){return v==0;}),
        "A paused source must keep its position across global pause and gain changes");
  mixer.setPaused(handle,false);
  const auto resumed=mixer.mix(512);
  check(mixer.position(handle)>cursor && std::any_of(resumed.begin(),resumed.end(),[](float v){return v!=0;}),
        "Resuming a source must continue from its paused cursor");
  const auto source=mixer.description(handle);
  const auto finishFrames=static_cast<std::uint32_t>((source.duration+.1)*48000);
  mixer.mix(finishFrames);
  check(mixer.playing(handle) && mixer.position(handle)<source.frames,"A looping source must wrap its cursor");
  mixer.release(handle);
  const auto oneShot=mixer.load(levels.assets().resolveReference("assets:/portal.wav"),false,0.5F);
  mixer.play(oneShot);
  mixer.mix(finishFrames);
  check(!mixer.playing(oneShot) && mixer.position(oneShot)==source.frames,
        "A completed one-shot must stop at the last PCM frame");
  mixer.release(oneShot);
  auto entity=runtime.entity("hero");
  runtime.world().addComponent(entity,game::Animator{"assets:/motion.json","idle",true});
  runtime.world().addComponent(entity,game::AudioSource{"assets:/portal.wav",false,false,0.5F,true});
  PresentationRuntime presentation(runtime,levels.assets(),false);
  presentation.update(0.1);check(presentation.animations().size()==1,"Animator must produce a renderer frame");
  runtime.world().tryGet<game::Animator>(entity)->state="run";presentation.play(entity);presentation.update(0.1);
  check(presentation.animations().at(0).clip==1,"Reflected state must drive renderer clip");
  check(presentation.audioStarts()==1 && presentation.mixedEnergy()>0.01,"Gameplay sound must reach real mixer");
  const double energy=presentation.mixedEnergy();
  runtime.world().tryGet<game::AudioSource>(entity)->volume=0;
  presentation.update(.05);
  check(presentation.audioStarts()==1 && presentation.mixedEnergy()==energy,"A volume change must not replay the source");
  {
   AssetDatabase recoveryAssets(levels.assets().project());
   // Simulate the missing reference locally while other players keep using the project.
   recoveryAssets.setReferenceResolver([](const std::string& ref) -> std::optional<std::filesystem::path> {
    if (ref == "assets:/portal.wav") return std::filesystem::path{};
    return std::nullopt;
   });
   PresentationRuntime recovery(runtime,recoveryAssets,false);
   auto* audio=runtime.world().tryGet<game::AudioSource>(entity);
   audio->volume=.5F;
   recovery.update(0);
   recovery.stop(entity);
   recovery.pause(entity,true);
   recovery.pause(entity,false);
   check(recovery.soundCount()==0,"Silent transport commands must preserve an unavailable source");
   recoveryAssets.setReferenceResolver({});
   check(!recovery.errors().empty() && recovery.soundCount()==0,"Unavailable audio must retain a diagnostic");
   recovery.update(0);
   check(recovery.soundCount()==0,"Passive synchronization must keep failed sources bounded");
   recovery.play(entity);
   recovery.update(.1);
   check(recovery.audioStarts()==1 && recovery.mixedEnergy()>.01,
         "Explicit play must retry a source after its file becomes available");
  }
  runtime.pause();auto time=presentation.animations().at(0).time;presentation.update(0);
  check(presentation.animations().at(0).time==time,"Paused animation must stay frozen");
  const auto sounds=presentation.soundCount();runtime.resume();runtime.world().destroyEntity(entity);presentation.update(0.1);
  check(presentation.animations().empty() && presentation.soundCount()+1==sounds,"Destroyed entities must release their presentation");
  levels.preload("assets:/destination.azurelevel");
  const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(5);
  do{levels.poll();std::this_thread::yield();}while(levels.loading() && std::chrono::steady_clock::now()<deadline);
  check(levels.preloaded("assets:/destination.azurelevel"),"Background candidate must become ready");
  levels.request("assets:/destination.azurelevel");check(levels.poll(),"Prepared level must change at the boundary");presentation.update(0.1);
  check(presentation.errors().empty(),"Public presentation assets must be valid");
  std::cout<<"World animation, real audio, pause, entity destruction and level replacement passed\n";
 }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
