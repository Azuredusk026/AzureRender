#pragma once

#include "render/sky/SkySettings.hpp"
#include "runtime/StudioLightLibrary.hpp"
#include "ui/PreviewImage.hpp"

namespace azurerender {

// A CPU view of the library for ImGui's async preview worker. The render
// viewport always loads the full world, never this reduced source.
class StudioLightPreview {
public:
    static constexpr int columns = 6, rows = 3, capacity = columns * rows;
    static constexpr unsigned width = 480, height = 202;
    static constexpr float spanDegrees = float(width) * 360.F / 1024.F;
    static ui::PreviewImage::Source contactSheet(const std::vector<StudioLight>& lights);
    ui::PreviewImage::Source lighting(const StudioLight& light, const SkySettings& sky, bool probes);
private:
    // One instance per inspector. PreviewImage serializes all access on its
    // worker, so dragging a slider never needs to re-open the preview EXR.
    struct Cache;
    std::shared_ptr<Cache> cache_;
};

} // namespace azurerender
