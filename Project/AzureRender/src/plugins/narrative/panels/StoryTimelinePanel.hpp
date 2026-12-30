#pragma once

#include <nlohmann/json.hpp>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>

namespace azurerender {
namespace narrative { class PreviewDraft; }
namespace story {
class TimelineAudition;
struct NodeEdit;

// A transient draft owns its baseline and follows one document weakly.
struct TimelineState {
    std::string node, actor, lane, audio;
    std::shared_ptr<story::TimelineAudition> audition;
    unsigned cueStarts = 0;
    std::uint64_t heldRevision = 0;
    bool sound = true;
    int selected = -1, lanePage = 0;
    std::shared_ptr<narrative::PreviewDraft> preview;
    bool running = false, scrubbing = false, drag = false, resize = false;
    double time = 0, duration = 1, mouseX = 0, start = 0, requested = -1;
    std::optional<double> selectedSeconds;
    nlohmann::json original, draft;

    bool busy() const { return drag || running || scrubbing || preview; }
    void stop();
    nlohmann::json observation() const;
};

void drawTimeline(const NodeEdit&,TimelineState&,nlohmann::json& snapshot,const nlohmann::json& node);
} // namespace story
} // namespace azurerender
