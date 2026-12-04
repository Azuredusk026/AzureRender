#pragma once

#include <cstdint>
#include <optional>

namespace azurerender {

enum class FrameHoldAction { Live, Capture, Replay };

struct FrameHoldView {
    std::uint64_t revision;
    std::uint32_t width;
    std::uint32_t height;
    std::uintptr_t owner = 0;
};

class FrameHold {
public:
    FrameHoldAction plan(bool requested, FrameHoldView view) noexcept {
        if (!requested || !view.width || !view.height) {
            reset();
            return FrameHoldAction::Live;
        }
        if (captured_ && captured_->revision == view.revision && captured_->owner == view.owner
            && captured_->width == view.width && captured_->height == view.height)
            return FrameHoldAction::Replay;
        return FrameHoldAction::Capture;
    }

    void captured(FrameHoldView view) noexcept { captured_ = view; }
    void reset() noexcept { captured_.reset(); }

private:
    std::optional<FrameHoldView> captured_;
};

} // namespace azurerender
