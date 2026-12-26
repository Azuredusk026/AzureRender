#pragma once

namespace azurerender {
struct ScreenLensSettings {
    float rain = 0, ripple = 0, radius = 0, focus = 5, range = 2;
    bool weatherFirst = false;

    [[nodiscard]] bool active() const noexcept { return rain > 0 || ripple > 0 || radius > 0; }
};
} // namespace azurerender
