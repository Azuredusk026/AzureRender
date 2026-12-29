#include "plugins/narrative/authoring/TimelineAudition.hpp"
#include "assets/audio/AudioCodec.hpp"
#include "editor/EditorContext.hpp"
#include "plugins/narrative/authoring/StoryTimeline.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <vector>

namespace azurerender::story {
nlohmann::json timelineClip(const EditorContext& context, const std::string& entity) {
    const auto source = context.componentData(entity, "azure.audio-source");
    if (!source.is_object() || !source.value("enabled", true)) return nullptr;
    const auto path = context.assets().resolveReference(source.at("asset").get<std::string>());
    if (std::filesystem::file_size(path) > 1024 * 1024) return nullptr;
    auto reader = openAudioFileReader(path);
    const auto info = reader->description();
    const double offset = source.value("startOffsetSeconds", 0.);
    if (!info.channels || !info.frames || !info.sampleRate || !(offset >= 0 && offset < info.duration))
        throw std::invalid_argument("Invalid clip or initial offset for " + entity);
    nlohmann::json sample = {{"length", info.duration}, {"offset", offset}, {"loop", source.value("loop", false)}};
    if (info.frames > 512 * 1024 / info.channels) return sample;
    std::array<float, 384> peaks{};
    std::vector<float> block(4096 * info.channels);
    for (std::uint64_t first = 0; first < info.frames;) {
        const auto count = reader->read(block.data(), std::min<std::uint64_t>(4096, info.frames - first));
        if (!count) throw std::runtime_error("Truncated timeline clip: " + entity);
        for (std::uint64_t i = 0; i < count; ++i) {
            auto& peak = peaks[(first + i) * peaks.size() / info.frames];
            for (unsigned c = 0; c < info.channels; ++c)
                peak = std::max(peak, std::abs(block[i * info.channels + c]));
        }
        first += count;
    }
    sample["peaks"] = peaks;
    return sample;
}

TimelineAudition::TimelineAudition(const EditorContext& context, const nlohmann::json& node, bool device)
    : audio_(device), cues_({{"audio", node.value("audio", nlohmann::json::array())}}) {
    for (const auto& cue : cues_.at("audio")) {
        const auto id = cue.at("entity").get<std::string>();
        if (clips_.count(id)) continue;
        const auto source = context.componentData(id, "azure.audio-source");
        if (!source.is_object() || !source.value("enabled", true))
            throw std::invalid_argument("No active audio source for " + id);
        const auto path = context.assets().resolveReference(source.at("asset").get<std::string>());
        const bool loop = source.value("loop", false);
        const auto handle = audio_.load(path, loop, 0);
        const auto mix = context.componentData(id, "azure.audio-mix");
        float gain = 1;
        if (mix.is_object())
            gain = mix.value("muted", false) ? 0.F : mix.value("master", 1.F)*mix.value("gain", 1.F);
        clips_.emplace(id, Clip{handle, loop, source.value("startOffsetSeconds", 0.),
                                 audio_.description(handle).duration, gain});
    }
}

unsigned TimelineAudition::present(double seconds) {
    if (!(seconds >= 0 && seconds <= 86400)) throw std::invalid_argument("Invalid audition time");
    if (last_ >= 0 && seconds < last_) {
        for (auto& [id, clip] : clips_) {
            audio_.stop(clip.handle);
            clip.cue = -1;
        }
    } else if (last_ >= 0 && !audio_.hasDevice() && seconds > last_) {
        const auto frames = static_cast<unsigned>(std::min(seconds - last_, .25)*48000);
        if (frames) for (float sample : audio_.mix(frames)) energy_ += sample * sample;
    }
    const bool opening = last_ < 0 || seconds < last_;
    last_ = seconds;
    unsigned starts = 0;
    const auto current = activeCues(cues_, seconds);
    for (auto& [id,clip] : clips_) {
        if (clip.cue>=0 && !current.contains(id)) {
            audio_.stop(clip.handle);
            clip.cue=-1;
        }
    }
    for (const auto& [id, cue] : current.items()) {
        auto& clip = clips_.at(id);
        const double at = cue.value("start", 0.);
        if (clip.cue == at) continue;
        const float volume = cue.at("volume").get<float>() * clip.gain;
        const double lag = std::max(0.,seconds - at);
        const double fade = cue.value("fadeSeconds", 0.);
        const auto remaining = static_cast<std::uint32_t>(std::lround(std::max(0., fade-lag)*1000));
        const bool bounded=cue.contains("duration");
        const bool restart=clip.cue>=0 && (clip.bounded || bounded || cue.value("channel","")=="voice");
        if (restart) audio_.stop(clip.handle);
        clip.cue=at;
        clip.bounded=bounded;
        if (!opening && !restart && audio_.playing(clip.handle)) {
            audio_.setVolume(clip.handle, volume, remaining);
            continue;
        }
        if (!(clip.length > 0 && clip.offset >= 0 && clip.offset < clip.length))
            throw std::invalid_argument("Invalid start offset for " + id);
        double start = lag + clip.offset;
        if (clip.loop) start = std::fmod(start, clip.length);
        else if (start >= clip.length) continue;
        audio_.setVolume(clip.handle, remaining ? volume * static_cast<float>(lag/fade) : volume);
        audio_.play(clip.handle, start);
        if (remaining) audio_.setVolume(clip.handle, volume, remaining);
        ++starts;
    }
    return starts;
}
} // namespace azurerender::story
