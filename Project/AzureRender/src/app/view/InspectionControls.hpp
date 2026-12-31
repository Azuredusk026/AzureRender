#pragma once

#include "app/TechnicalSequence.hpp"
#include "app/view/ViewNavigation.hpp"
#include "render/features/screen_effects/DisplayPipelines.hpp"

#include <cstdint>
#include <optional>
#include <string>

struct AzureRenderOptions;

namespace azurerender {
struct HudContent;
struct QaProfile;
struct RenderSettings;

class InspectionControls {
public:
    enum class Request { None, Restart, Screenshot, HudEnabled };
    struct Change {
        Request request = Request::None;
        std::string message;
    };
    struct Framing {
        bool centerSubject = false;
        bool pause = false;
    };

    ViewNavigation camera;
    bool hud = false;

    // Policy is evaluated after project settings, and again after a document is attached.
    [[nodiscard]] Change start(const AzureRenderOptions&, RenderSettings&);
    [[nodiscard]] Framing attach(const AzureRenderOptions&, const QaProfile&, bool editorUi,
                                 RenderSettings&);
    [[nodiscard]] Change key(int code, int action, RenderSettings&);
    [[nodiscard]] static DisplayPipelines::Bloom bloom(const QaProfile&, bool previewOnly) noexcept;
    [[nodiscard]] static const char* help() noexcept;
    [[nodiscard]] std::string describe(const RenderSettings&) const;

    [[nodiscard]] bool technical() const noexcept { return sequence_.has_value(); }
    [[nodiscard]] std::uint32_t chapter() const noexcept { return frame_.index; }
    [[nodiscard]] bool overlayEnabled() const noexcept { return hud || technical(); }
    [[nodiscard]] bool panelEnabled() const noexcept { return hud && (!technical() || frame_.showPanel); }
    [[nodiscard]] HudContent overlay() const;
    [[nodiscard]] std::string advanceCapture(std::uint64_t frame, RenderSettings&);

private:
    [[nodiscard]] Change portfolio(RenderSettings&);
    std::optional<TechnicalSequence> sequence_;
    TechnicalFrame frame_;
    std::uint64_t fps_ = 0;
};
} // namespace azurerender
