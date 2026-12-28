#pragma once
#include "render/SpatialAntiAliasing.hpp"
#include <nlohmann/json.hpp>

namespace azurerender {
inline nlohmann::json sceneUpscalingReport(const SceneUpscalingHistory& history) {
    const auto& f=history.last;
    const bool submitted=history.frames!=0;
    const bool active=f.easu && f.rcas;
    const bool smaller=f.input.width<f.output.width || f.input.height<f.output.height;
    const char* path=!submitted ? "none" : active ? "fsr1-easu-rcas" :
        f.easu || f.rcas ? "incomplete" : f.replay ? "held-frame" :
        !f.enabled ? "disabled" : !f.display ? "none" :
        smaller ? "linear" : f.mode==2 ? "ssaa-resolve" : "native";
    const char* fallback=!submitted ? "no-submission" : active ? nullptr :
        f.easu || f.rcas ? "partial-recording" : f.replay ? "held-frame" :
        !f.enabled ? "spatial-disabled" : !f.display ? "display-culled" :
        f.diagnostic ? "diagnostic-view" : smaller ? "no-upscaler" :
        f.scalePercent<100 ? "rounded-to-output" : "native-resolution";
    return {{"path",path},{"enabled",active},{"spatialEnabled",f.enabled},{"scalePercent",f.scalePercent},
        {"easuExecuted",f.easu},{"rcasExecuted",f.rcas},
        {"edgeFilterExecuted",f.edgeFilter},{"edgeFilterFrames",history.edgeFilterFrames},
        {"ssaaLineFilterExecuted",f.ssaaLineFilter},{"ssaaLineFilterFrames",history.ssaaLineFilterFrames},
        {"renderWidth",f.render.width},{"renderHeight",f.render.height},
        {"inputWidth",f.input.width},{"inputHeight",f.input.height},
        {"outputWidth",f.output.width},{"outputHeight",f.output.height},
        {"sharpnessStops",f.rcas ? nlohmann::json(f.sharpnessStops) : nlohmann::json(nullptr)},
        {"fallbackReason",fallback ? nlohmann::json(fallback) : nlohmann::json(nullptr)},
        {"submission",history.submission},{"submittedFrames",history.frames},
        {"easuFrames",history.easuFrames},{"rcasFrames",history.rcasFrames}};
}
}
