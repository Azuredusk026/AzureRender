#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vulkan/vulkan.h>

struct AzureRenderOptions;

namespace azurerender {
class ISceneRenderer;
class ViewSampling;
struct MainLightShadowLayout;
struct QaProfile;
struct RenderSettings;
struct ScreenStatus;

namespace capture {

// Borrowed only while exporting a completed capture. No command buffers,
// mutable frame state, or presentation callbacks cross this boundary.
struct CaptureView {
    const RenderSettings& authored;
    const RenderSettings& effective;
    const QaProfile& qa;
    const ScreenStatus& screen;
    const ViewSampling& sampling;
    const MainLightShadowLayout& shadows;
    const ISceneRenderer* scene;
    std::array<float, 3> position, target;
    float rotation;
    bool hud;
};

struct CaptureRaster {
    VkExtent2D extent;
    VkFormat color, depth, normal;
    std::size_t masks, slots;
    int requestedSamples;
};

struct CaptureSession {
    const AzureRenderOptions& options;
    std::filesystem::path output, rampProfile, rampAtlas;
    std::string asset, gpu;
    std::uint64_t captured, rendered;
};

[[nodiscard]] std::string captureManifest(const CaptureSession&, const CaptureView&, const CaptureRaster&);

} // namespace capture
} // namespace azurerender
