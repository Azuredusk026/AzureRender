#pragma once

#include "Widgets.hpp"
#include "localization/Localization.hpp"
#include <algorithm>
#include <deque>
#include <functional>
#include <string>

namespace azurerender::ui {

// Owned by one UI host. Actions run on its UI thread after the overlay closes.
class ToastService {
public:
    using Observer = std::function<void(const std::string&)>;
    using Action = std::function<void()>;

    void post(std::string id, std::string text, StatusKind kind = StatusKind::Success,
              std::string actionLabel = {}, Action action = {}) {
        auto same = [&](const Notice& n) { return n.id == id; };
        notices_.erase(std::remove_if(notices_.begin(), notices_.end(), same), notices_.end());
        if (notices_.size() == capacity) notices_.pop_front();
        const float seconds = action || kind == StatusKind::Error ? 6.F : 3.F;
        notices_.push_back({std::move(id), std::move(text), kind, seconds,
                            std::move(actionLabel), std::move(action)});
    }

    void draw(float dpi, const Observer& observe, ImVec2 corner = {}) {
        if (notices_.empty()) return;
        const auto* viewport = ImGui::GetMainViewport();
        const float margin = 12.F * dpi;
        const float width = std::clamp(viewport->WorkSize.x - 2 * margin, 1.F, 380.F * dpi);
        // Actionable notices must leave the asset tools and console tabs reachable.
        const float maxRight = viewport->WorkPos.x + viewport->WorkSize.x - margin;
        const float maxBottom = viewport->WorkPos.y + viewport->WorkSize.y - 38.F * dpi;
        const float right = corner.x > viewport->WorkPos.x + width + 2 * margin ?
            std::min(maxRight, corner.x - margin) : maxRight;
        float bottom = corner.y > viewport->WorkPos.y + viewport->WorkSize.y * .35F ?
            std::min(maxBottom, corner.y - margin) : maxBottom;
        Action pending;
        for (auto it = notices_.rbegin(); it != notices_.rend(); ++it) {
            auto& notice = *it;
            const auto name = "###toast-" + notice.id;
            ImGui::SetNextWindowPos({right, bottom}, ImGuiCond_Always, {1, 1});
            ImGui::SetNextWindowSize({width, 0});
            ImGui::SetNextWindowSizeConstraints({width, 0}, {width, viewport->WorkSize.y * .25F});
            ImGui::SetNextWindowBgAlpha(.97F);
            const auto flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoDocking |
                ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing |
                ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_AlwaysAutoResize;
            if (ImGui::Begin(name.c_str(), nullptr, flags | (notice.action ? 0 : ImGuiWindowFlags_NoInputs))) {
                statusText(notice.text.c_str(), notice.kind);
                observe("toast." + notice.id);
                if (notice.action) {
                    if (button(notice.actionLabel.c_str())) {
                        pending = notice.action;
                        notice.seconds = 0;
                    }
                    observe("toast." + notice.id + ".action");
                    ImGui::SameLine();
                    if (button(tr("关闭"))) notice.seconds = 0;
                }
                bottom -= ImGui::GetWindowHeight() + 6.F * dpi;
            }
            if (!notice.action || !ImGui::IsWindowHovered()) notice.seconds -= ImGui::GetIO().DeltaTime;
            ImGui::End();
        }
        notices_.erase(std::remove_if(notices_.begin(), notices_.end(),
            [](const Notice& n) { return n.seconds <= 0; }), notices_.end());
        if (pending) pending();
    }

private:
    struct Notice {
        std::string id, text;
        StatusKind kind;
        float seconds;
        std::string actionLabel;
        Action action;
    };
    static constexpr std::size_t capacity = 3;
    std::deque<Notice> notices_;
};
}
