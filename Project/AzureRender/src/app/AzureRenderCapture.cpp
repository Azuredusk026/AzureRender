#include "AzureRenderApp.hpp"
#include "app/capture/CaptureManifest.hpp"
#include "app/capture/PerformanceReport.hpp"
#include "extensions/ISceneRenderer.hpp"

#include <filesystem>
#include <vector>

void AzureRenderApp::writeCaptureManifest(const std::uint64_t renderedFrames) const {
    using namespace azurerender::capture;
    const CaptureSession session{
        runOptions_, captureReplay_.manifestPath(), resourceLocator_.rampProfile(), resourceLocator_.rampAtlas(),
        resolvedAssetPath_, gpu_.info().selectedGpuName, captureReplay_.captured(), renderedFrames};
    const CaptureView view{
        renderSettings_, effectiveRenderSettings_, qa_, renderPipeline_->screenStatus(), sampling_, mainLightShadow_,
        sceneRenderer_.get(), cameraPosition_, cameraTarget_, rotationAngle_, hudEnabled_};
    const CaptureRaster raster{
        sceneRenderExtent_, kHdrSceneColorFormat, depthFormat_, normalFormat_,
        sceneTargets_ ? sceneTargets_->size() : 0, kMaxFramesInFlight,
        sampling_.multisampleRequested() ? engineSettings_->get("render.msaaSamples").get<int>() : 1};
    captureReplay_.writeManifest(captureManifest(session, view, raster));
}

void AzureRenderApp::drainGpuTimings() {
    while (const auto slot = viewTimestamps_.oldest()) collectGpuTiming(*slot);
}

void AzureRenderApp::collectGpuTiming(const std::size_t frameIndex) {
    const auto timing = viewTimestamps_.retire(frameIndex);
    if (!timing) return;
    const auto& submitted = timing->submission;
    if (submitted.localSerial) {
        auto* owner = submitted.localOwner == sceneRenderer_.get() ? sceneRenderer_.get() :
            submitted.localOwner == preparedRenderer_.get() ? preparedRenderer_.get() : nullptr;
        if (owner) owner->retireLocalRead(static_cast<unsigned>(frameIndex), localReadReport_);
        const auto& local = localReadReport_.complete;
        if (runOptions_.gpuTimingEnabled && local.serial == submitted.localSerial &&
            (localReadSamples_.empty() || localReadSamples_.back().serial < local.serial)) {
            if (localReadSamples_.size() == 8192) localReadSamples_.pop_front();
            localReadSamples_.push_back(local);
        }
    }
    if (submitted.inspected) {
        std::vector<float> times;
        times.reserve(timing->passes.size());
        for (const auto& pass : timing->passes) times.push_back(static_cast<float>(pass.milliseconds));
        applicationFrontend_->retireTimings(frameIndex, timing->frameMs, times);
    }
    if (submitted.localSerial && timing->frameMs >= 0 &&
        (submitted.inspected || (runOptions_.gpuTimingEnabled && timing->complete))) {
        localReadReport_.frame = {submitted.localSerial,
            static_cast<azurerender::rhi::LocalReadPath>(submitted.path), timing->frameMs};
    }
    if (runOptions_.gpuTimingEnabled) gpuHistory_.add(*timing, runOptions_.gpuPassTimingEnabled);
}

void AzureRenderApp::printGpuTimingSummary() const {
    if (!runOptions_.gpuTimingEnabled || !gpuHistory_.totals().samples) return;
    using namespace azurerender::capture;
    const PacingSamples pacing{
        engineSettings_->get("runtime.maxFrameRate").get<unsigned>(), lastEffectiveFrameRate_,
        gpu_.usesWindowSurface() && engineSettings_->get("runtime.vsync").get<bool>(),
        frameRateChanges_, framePacingWaitFrames_, framePacingWaitMilliseconds_,
        presentReturnFrames_, presentReturnIntervalsMs_};
    const PerformanceReport report{
        gpuHistory_, submissionCounters_, resourceFrameSamples_, gpu_, sceneRenderer_.get(), renderExtent_,
        renderSettings_.renderPath, resolvedAssetPath_, captureReplay_.routeFrames(), pacing};
    report.write(std::filesystem::u8path(runOptions_.gpuTimingOutput));
}
