#pragma once

#include "app/ApplicationFrontend.hpp"
#include "app/AzureRenderInternal.hpp"
#include "app/GpuTimingHistory.hpp"
#include "app/view/InspectionPresets.hpp"
#include "extensions/ISceneRenderer.hpp"

#include <iomanip>
#include <sstream>

namespace azurerender {
// Borrowed while formatting the optional diagnostics panel. The panel never
// owns a renderer, a frame slot or an upload target.
struct PanelInput {
    const std::string& gpu;
    VkExtent2D extent;
    const RenderSettings& settings;
    const ISceneRenderer* scene;
    const ApplicationFrontend& frontend;
    const GpuTimingHistory::Totals& timing;
    bool measuring;
};

inline std::string inspectionPanel(const PanelInput& input) {
    std::ostringstream text;
    text << "AZURERENDER VULKAN RENDERER\n"
         << "GPU  : " << internal::printableHudText(input.gpu, 46) << '\n'
         << "FRAME: " << input.extent.width << 'X'
         << input.extent.height
         << "  VIEW: " << kDisplayDiagnostics.at(input.settings.diagnosticView).hud
         << "  STYLE: " << (input.settings.stylizedLightingEnabled ? "ON" : "OFF")
         << "  OUTLINE: " << (input.settings.innerOutlineEnabled ? "ON" : "OFF")
         << '\n';
    if (input.scene) input.scene->appendHudText(text);
    text << std::fixed << std::setprecision(2);
    if (input.scene && input.scene->capabilities().supportsNprRampComposition)
        text << "TOON : RAMP V1 / 10 CLASSES  MASK " << input.settings.styleMaskStrength
             << "  LEGACY THRESHOLD " << input.settings.diffuseBandThreshold << '\n';
    input.frontend.appendHud(text);
    const auto& timing = input.timing;
    if (timing.samples > 0) {
        const double count = static_cast<double>(timing.samples);
        text << "GPU MS: SHADOW "
             << timing.shadowTotalMs / count
             << "  MAIN " << timing.sceneTotalMs / count
             << "  OUTLINE " << timing.postProcessTotalMs / count
             << "  TOTAL " << timing.frameTotalMs / count;
    } else if (input.measuring) {
        text << "GPU MS: WARMING UP";
    } else {
        text << "GPU MS: ENABLE WITH --HUD OR --GPU-TIMING";
    }
    return text.str();
}
} // namespace azurerender
