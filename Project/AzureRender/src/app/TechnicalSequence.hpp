#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <limits>
#include <stdexcept>

namespace azurerender {

struct TechnicalChapter {
    const char* key;
    const char* name;
    const char* title;
    const char* subtitle;
    std::uint32_t view;
    bool hud;
};

// Capture metadata, view settings and overlays use the same chapter boundaries.
inline constexpr std::array<TechnicalChapter, 5> kTechnicalChapters{{
    {"beauty", "Beauty", "BEAUTY RENDER", "STYLIZED FORWARD OUTPUT", 0, false},
    {"world-normal", "World Normal", "WORLD NORMAL", "GEOMETRIC NORMAL ATTACHMENT", 1, false},
    {"internal-outline", "Internal Outline", "INTERNAL OUTLINE", "DEPTH + NORMAL EDGE RESPONSE", 2, false},
    {"shadow-map", "Shadow Map", "SHADOW MAP", "2048 X 2048 LIGHT SPACE DEPTH", 3, false},
    {"beauty-hud", "Beauty + HUD", "BEAUTY + GPU HUD", "LIVE VULKAN PASS TIMING", 0, true},
}};

struct TechnicalFrame {
    std::uint32_t index = std::numeric_limits<std::uint32_t>::max();
    float fade = 0;
    float titleOpacity = 0;
    bool showTitle = false;
    bool showPanel = false;

    const TechnicalChapter& chapter() const { return kTechnicalChapters.at(index); }
};

struct TechnicalSequence {
    const std::uint64_t chapterFrames;
    const std::uint64_t fadeFrames;
    const std::uint64_t titleFrames;
    const std::uint64_t titleFade;

    TechnicalSequence(std::uint64_t frames, std::uint64_t fps)
        : chapterFrames(frames / kTechnicalChapters.size()),
          fadeFrames(std::min(chapterFrames / 3, std::max<std::uint64_t>(1, fps * 35 / 100))),
          titleFrames(std::min(chapterFrames, fps * 2)),
          titleFade(std::max<std::uint64_t>(1, std::min(fps / 4, titleFrames / 4))) {
        if (!chapterFrames || frames % kTechnicalChapters.size() || !fps || fps > 240)
            throw std::invalid_argument("Invalid technical sequence length or frame rate");
    }

    [[nodiscard]] TechnicalFrame at(std::uint64_t frame) const {
        TechnicalFrame result;
        result.index = static_cast<std::uint32_t>(
            std::min<std::uint64_t>(frame / chapterFrames, kTechnicalChapters.size() - 1));
        const auto local = frame % chapterFrames;
        result.showPanel = result.chapter().hud && local >= fadeFrames;
        if (local < fadeFrames)
            result.fade = 1.F - float(local) / float(fadeFrames);
        else if (local >= chapterFrames - fadeFrames)
            result.fade = float(local - (chapterFrames - fadeFrames) + 1) / float(fadeFrames);

        result.showTitle = local < titleFrames;
        if (result.showTitle) {
            if (local < titleFade)
                result.titleOpacity = float(local) / float(titleFade);
            else if (local >= titleFrames - titleFade)
                result.titleOpacity = float(titleFrames - local) / float(titleFade);
            else
                result.titleOpacity = 1.F;
        }
        return result;
    }
};

} // namespace azurerender
