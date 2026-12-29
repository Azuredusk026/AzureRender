#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <string>

namespace azurerender {
class GameUi;

// Only valid during a draw call. Widget positions use screen coordinates.
struct EditorPanelUi {
    float dpi = 1.F;
    std::function<void(const std::string&)> observe;
    std::function<void(const std::string&, const std::array<float,4>&)> observeRect;
};

struct EditorViewportCanvas {
    const EditorPanelUi& ui;
    std::array<float,4> image;
    std::uint32_t width, height;
    GameUi* gameUi;
    bool hovered, sampling;
};
} // namespace azurerender
