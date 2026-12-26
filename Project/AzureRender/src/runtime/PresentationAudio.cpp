#include "runtime/PresentationRuntime.hpp"
#include "diagnostics/RuntimeDiagnostics.hpp"
#include "ecs/AudioMix.hpp"

namespace azurerender {
namespace {
std::string audioFailureKey(const game::AudioSource& source) {
    return source.asset + std::to_string(source.volume) + std::to_string(source.loop)
        + (source.autoplay ? std::to_string(source.startOffsetSeconds) : std::string{});
}
}


void PresentationRuntime::synchronizeAudio() {
    for(auto it=sounds_.begin();it!=sounds_.end();){
        auto* value=runtime_.world().tryGet<game::AudioSource>(it->first);
        auto& sound=it->second;
        if(!value||!value->enabled||runtime_.nodeId(it->first)!=sound.node||
            value->asset!=sound.asset||value->loop!=sound.loop) {
            audio_.release(sound.handle);
            it=sounds_.erase(it);
        }else{
            const auto volume = game::outputVolume(value->volume, runtime_.world().tryGet<game::AudioMix>(it->first));
            if(volume!=sound.volume) {
                audio_.setVolume(sound.handle,volume,value->gainFadeMs);
                sound.volume=volume;
            }
            ++it;
        }
    }
    runtime_.world().each<game::AudioSource>([&](auto entity,const auto& value){
        if(!value.enabled||value.asset.empty()||sounds_.count(entity))return;
        const auto key=audioFailureKey(value);
        if(failed_.count(key))return;
        AudioRuntime::Handle handle = 0;
        try {
            const auto volume = game::outputVolume(value.volume, runtime_.world().tryGet<game::AudioMix>(entity));
            handle = audio_.load(assets_.resolveReference(value.asset), value.loop, volume);
            if (value.autoplay) audio_.play(handle, value.startOffsetSeconds);
            sounds_.emplace(entity, Sound{value.asset, runtime_.nodeId(entity), handle, volume, value.loop});
            if (value.autoplay) ++starts_;
        } catch (const std::exception& error) {
            if (handle) audio_.release(handle);
            reportFailure(key, error);
        }
    });
}

void PresentationRuntime::mixAudio(double delta) {
    audio_.pauseAll(runtime_.state() == RuntimeLifecycle::State::Paused);
    if (!audio_.hasDevice() && delta > 0) {
        const auto samples = audio_.mix(static_cast<std::uint32_t>(std::min(delta, 0.25) * 48000));
        for (float sample : samples) energy_ += sample * sample;
    }
}

AudioRuntime::Handle PresentationRuntime::requireAudioSource(ecs::Entity entity) {
    synchronize();
    const auto found = sounds_.find(entity);
    if (found == sounds_.end()) throw std::runtime_error("Entity has no playable audio source");
    return found->second.handle;
}
void PresentationRuntime::play(ecs::Entity entity) {
    // Explicit playback retries the current source; frame synchronization stays bounded.
    const auto* source = runtime_.world().tryGet<game::AudioSource>(entity);
    if (source) failed_.erase(audioFailureKey(*source));
    const auto handle = requireAudioSource(entity);
    audio_.play(handle, source ? source->startOffsetSeconds : 0);
    ++starts_;
}
void PresentationRuntime::stop(ecs::Entity entity) {
    synchronize();
    if (const auto* source=activeAudioSource(entity)) audio_.stop(source->handle);
}
void PresentationRuntime::pause(ecs::Entity entity, bool paused) {
    synchronize();
    if (const auto* source=activeAudioSource(entity)) audio_.setPaused(source->handle, paused);
}
const PresentationRuntime::Sound* PresentationRuntime::activeAudioSource(ecs::Entity entity) const {
    if (revision_ != runtime_.sceneRevision()) return nullptr;
    const auto found = sounds_.find(entity);
    const auto* source = runtime_.world().tryGet<game::AudioSource>(entity);
    if (found == sounds_.end() || !source || !source->enabled ||
        source->asset != found->second.asset || source->loop != found->second.loop ||
        runtime_.nodeId(entity) != found->second.node) return nullptr;
    return &found->second;
}
bool PresentationRuntime::playing(ecs::Entity entity) const {
    const auto* source = activeAudioSource(entity);
    return source && audio_.playing(source->handle);
}
double PresentationRuntime::audioPosition(ecs::Entity entity) const {
    const auto* source = activeAudioSource(entity);
    if (!source) return 0;
    return static_cast<double>(audio_.position(source->handle)) / audio_.description(source->handle).sampleRate;
}

} // namespace azurerender
