#include "render/features/layered2d/Layered2DPost.hpp"
#include "app/SceneSamplingSettings.hpp"
#include "render/SceneRenderExtent.hpp"
#include "render/ScenePicking.hpp"
#include "AzureRenderApp.hpp"
#include "AzureRenderInternal.hpp"
#include "app/ViewExecution.hpp"
#include "app/RenderGraphReport.hpp"
#include "render/graph/RenderGraphSnapshot.hpp"
#include "diagnostics/RuntimeDiagnostics.hpp"
#include "render/CameraProjection.hpp"
#include "extensions/ISceneRenderer.hpp"
#include "platform/GlfwFrontend.hpp"
#include "render/RenderContext.hpp"
#include "render/RenderGraph.hpp"
#include "render/RenderFrameSnapshot.hpp"
#include "runtime/ScreenCameraSource.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <iomanip>
#include <iostream>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <utility>
#include <vector>

using namespace azurerender::internal;

void AzureRenderApp::drawFrame() {
    const auto frameStart = std::chrono::steady_clock::now();
    const double previousWait = submissionCounters_.waitsMs();
    ++gameplayFrame_;
    if (runOptions_.gpuTimingEnabled) ++submissionCounters_.frameAttempts;
    auto& sync = gpu_.sync();
    const auto frameSlot = sync.slot();
    sync.wait();
    frameExecution_.retire(frameSlot);
    cameraTargets_.complete(frameExecution_.completed());
    applicationFrontend_->retireFrameViews();
    const auto fenceEnd = std::chrono::steady_clock::now();
    if (runOptions_.gpuTimingEnabled)
        submissionCounters_.frameSlotWaitMilliseconds += std::chrono::duration<double, std::milli>(fenceEnd - frameStart).count();
    // Retire before a document change or a viewport resize releases targets.
    collectGpuTiming(frameSlot);
    applicationFrontend_->synchronizeRuntime();
    synchronizeGameUi();
    engineSettings_->applyPending();
    const auto* samplingRuntime = activeRuntime();
    effectiveRenderSettings_ = azurerender::resolveSceneSamplingSettings(
        engineSettings_, renderSettings_, samplingRuntime ? &samplingRuntime->world() : nullptr);
    if(settingsRevision_!=engineSettings_->revision()) {
        settingsRevision_=engineSettings_->revision();
        if(engineSettings_->get("diagnostics.verbose").get<bool>())
            azurerender::RuntimeDiagnostics::instance().info("settings","Applied setting layers: "+engineSettings_->describe().dump());
    }
    applicationFrontend_->synchronizeViewportCamera();
    const auto desired = azurerender::resolveSceneRenderExtent(
        renderExtent_.width, renderExtent_.height, effectiveRenderSettings_);
    const bool resizeRaster = sceneRenderExtent_.width != desired.width || sceneRenderExtent_.height != desired.height;
    const bool changeSampling =
        (!spatialAntiAliasing_.empty() &&
         spatialAntiAliasing_.front()->supersampled() != (effectiveRenderSettings_.antiAliasing == 2)) ||
        (effectiveRenderSettings_.antiAliasing == 3) != sampling_.temporalRequested() ||
        (effectiveRenderSettings_.antiAliasing == 4) != sampling_.multisampleRequested();
    if (resizeRaster && !changeSampling && !framebufferResized_ && !editorViewportResizeRequested_ &&
        engineSettings_->get("render.reuseScalePipelines").get<bool>()) {
        rebuildViewportTargets(renderExtent_, true);
    } else if ((resizeRaster || changeSampling) && !recreateSwapchain()) {
        return;
    }
    frameExecution_.resetWorkers(frameSlot, sync.fence());

    applicationFrontend_->refreshSceneAssets();

    const auto sampleTime = [this] {
        return runOptions_.gpuTimingEnabled ? std::chrono::steady_clock::now()
                                            : std::chrono::steady_clock::time_point{};
    };
    submissionCounters_.preloadMs = submissionCounters_.rendererCommitMs = submissionCounters_.rendererFallbackMs = 0;
    const auto pollStart = sampleTime();
    const bool committed = kernel_.levels && kernel_.levels->poll();
    const auto pollEnd = sampleTime();
    const double commitMs = committed ? kernel_.levels->lastCommitMilliseconds() : 0;
    if (committed) {
        runOptions_.sceneDocument = kernel_.runtime.snapshotScene();
        azurerender::RuntimeDiagnostics::instance().info("runtime", "Level committed: " + runOptions_.sceneDocument->sceneId);
    }

    const auto snapshotEnd = committed ? sampleTime() : pollEnd;
    const bool windowed = gpu_.usesWindowSurface();
    std::uint32_t imageIndex = 0;
    const auto acquireStart = windowed ? std::chrono::steady_clock::now() : decltype(frameStart){};
    const VkResult acquireResult = sync.acquire(imageIndex);
    if (windowed) {
        if (runOptions_.gpuTimingEnabled)
            submissionCounters_.acquireMilliseconds += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - acquireStart).count();
        if (acquireResult == VK_ERROR_OUT_OF_DATE_KHR) {
            framebufferResized_ = false;
            recreateSwapchain();
            return;
        }
        if (acquireResult != VK_SUCCESS && acquireResult != VK_SUBOPTIMAL_KHR) {
            vkCheck(acquireResult, "vkAcquireNextImageKHR");
        }
    }

    const auto preview = gameUi_ && gameUi_->needsPreview() && !applicationFrontend_->supportsEditorUi();
    const auto readback = captureReplay_.needsReadback() || preview
        ? captureReplay_.acquire(gpu_.allocator(), gpu_.output().extent, gpu_.output().format, preview)
        : VK_NULL_HANDLE;

    if (runOptions_.technicalSequence) {
        updateTechnicalSequenceState(captureReplay_.captured());
    }
    applicationFrontend_->drawPanels(imageIndex);
    applicationFrontend_->synchronizeRuntime();synchronizeGameUi();
    if (gameUi_ && !applicationFrontend_->supportsEditorUi()) gameUi_->enablePreview();
    azurerender::SceneFrameData frameData;
    SceneFrameTimes sceneTimes{};
    const auto sceneStart = sampleTime();
    buildSceneFrameData(frameData, runOptions_.gpuTimingEnabled ? &sceneTimes : nullptr);
    const auto sceneEnd = sampleTime();
    // UI commands and Play/Stop may replace settings while building this frame.
    // Bind the LUT only after the final settings are available for recording.
    if (gameUi_ && gameUi_->layers()) azurerender::applyLayered2DPost(gameUi_->layeredState(), effectiveRenderSettings_);
    applicationFrontend_->applyViewportDiagnostic();
    const auto localBeforeRecording=localReadReport_.recorded;
    if (sceneRenderer_) frameData.playback = playback_.prepare(frameData, sceneRenderer_->sceneState());
    const azurerender::RenderFrameSnapshot frameSnapshot(frameData);
    const auto& frame = frameSnapshot.frame();
    azurerender::RenderContext sceneContext;
    azurerender::ScreenFrameInput screen;
    const azurerender::ViewFrameInput frameInput{frame, sceneContext, *sceneTargets_, sceneRenderer_.get(),
        sampling_.multisample(), sampling_.temporal(), {}, frameExecution_.submitted(), &screen};
    std::chrono::steady_clock::time_point rendererEnd, recordStart, recordEnd;
    std::uint64_t submission = 0;
    try {
        if (frameInput.scene) {
            frameInput.scene->updateFrame(frame);
            playback_.publish(frame.playback);
        }
        rendererEnd = sampleTime();
        applicationFrontend_->updateGizmoScreenData();
        if (pendingPickRequested_) {
            pendingPickRequested_ = false;
            pickPrimitive(frame, pendingPickX_, pendingPickY_);
        }
        // The frame fence retired this window's previous contents, so the ring
        // cursor restarts at the window base before any upload allocates.
        uploadRing_.beginFrame(static_cast<std::uint32_t>(frameSlot));
        updateHudBuffer(frameSlot);
        updateGameUi(frameData.deltaSeconds);
        buildRenderContext(sceneContext, frame.renderSettings, frame.sceneSnapshot.get(), false);
        sceneContext.currentFrame = static_cast<std::uint32_t>(frameSlot);
        sceneContext.imageIndex = imageIndex;
        sceneContext.localReadReport = &localReadReport_;
        sceneContext.gpuTimingEnabled = timestampActive();
        if (sceneContext.gpuTimingEnabled) sceneContext.timestampQueryPool = timestampQueryPools_[frameSlot];
        screen = screenInputs(frame, sceneContext, readback);
        screen.secondaryViews = [this, &frame, &sceneContext](azurerender::RenderGraph& graph) {
            applicationFrontend_->scheduleFrameViews(graph, frame, sceneContext);
            return azurerender::ScreenCameraSource::sample(
                cameraTargets_.schedule(graph, frame, sceneContext, frameExecution_.nextSubmission()));
        };
        renderPipeline_->prepareFrame(frameInput);
        const auto requests = azurerender::ScreenCameraSource::collect(screen.effects, frame.camera, renderPipeline_->profile());
        const auto renderer = frameInput.scene ? frameInput.scene->name() : std::string_view{};
        cameraTargets_.prepareFrame(requests, sceneContext, frame, renderer, cameraFactories());
        {
            auto recording = frameExecution_.begin(frameSlot, sceneContext, rhi_->dynamicRenderingCommands(),
                                                    runOptions_.gpuTimingEnabled);
            recordStart = sampleTime();
            recordView(frameInput, recording);
        }
        recordEnd = sampleTime();
        submission = frameExecution_.submit(sync, imageIndex);
    } catch (...) {
        captureReplay_.cancelUnsubmitted();
        frameExecution_.abandon();
        renderPipeline_->abandoned(frameInput);
        cameraTargets_.cancel(frameExecution_.nextSubmission());
        applicationFrontend_->cancelFrameViews();
        throw;
    }
    // Publishing an accepted frame is CPU work. Stop the queue timer before
    // notifying screen features, target views, and the frontend.
    if (runOptions_.gpuTimingEnabled)
        submissionCounters_.submitMilliseconds += std::chrono::duration<double, std::milli>(sampleTime() - recordEnd).count();
    if (!runOptions_.runtimeReportPath.empty()) sceneUpscaling_.submitted(submission);
    if (readback) captureReplay_.submitted();
    renderPipeline_->submitted(frameInput, submission);
    cameraTargets_.submitted(submission);
    applicationFrontend_->submitFrameViews();
    if (timestampActive() || graphCapture_) {
        timestampQuerySubmitted_[frameSlot] = timestampActive();
        // The UI can change path before this query slot retires.
        timedSubmissions_[frameSlot]={gameplayFrame_,effectiveRenderSettings_.renderPath,
            localReadReport_.recorded>localBeforeRecording ? localReadReport_.recorded : 0, graphCapture_,
            sceneRenderer_.get()};
    }

    if (readback) {
        sync.wait("vkWaitForFences(screenshot)");
        captureReplay_.complete(captureReplay_.sequence() && !captureReplay_.done()
            ? std::filesystem::path{} : resourceLocator_.captureDirectory(),
            [this, preview](VkExtent2D size, const std::uint8_t* pixels) {
                if (preview && gameUi_ && gameUi_->needsPreview())
                    gameUi_->completePreview(size.width, size.height, pixels);
            });
    }

    if (windowed) {
        const auto presentStart = std::chrono::steady_clock::now();
        const VkResult presentResult = sync.present(gpu_.info().presentQueue, imageIndex, gpu_.timing().next(gameplayFrame_));
        if (runOptions_.gpuTimingEnabled) {
            const auto returned=std::chrono::steady_clock::now();
            submissionCounters_.presentMilliseconds += std::chrono::duration<double, std::milli>(returned - presentStart).count();
            if(presentResult==VK_SUCCESS && lastPresentReturn_!=std::chrono::steady_clock::time_point{}) {
                if(presentReturnFrames_.size()==8192) {
                    presentReturnFrames_.pop_front();
                    presentReturnIntervalsMs_.pop_front();
                }
                presentReturnFrames_.push_back(gameplayFrame_);
                presentReturnIntervalsMs_.push_back(std::chrono::duration<double,std::milli>(returned-lastPresentReturn_).count());
            }
            lastPresentReturn_=presentResult==VK_SUCCESS ? returned : std::chrono::steady_clock::time_point{};
        }
        if (presentResult == VK_ERROR_OUT_OF_DATE_KHR
            || presentResult == VK_SUBOPTIMAL_KHR
            || framebufferResized_) {
            framebufferResized_ = false;
            recreateSwapchain();
        } else if (presentResult != VK_SUCCESS) {
            vkCheck(presentResult, "vkQueuePresentKHR");
        }
    }
    if (editorViewportResizeRequested_
        && applicationFrontend_->readyForViewportResize()
    ) {
        editorViewportResizeRequested_ = false;
        recreateEditorViewportResources();
    }

    if (runOptions_.gpuTimingEnabled) {
        const auto* game = activeGame();
        const auto cost = submissionCounters_.completed(
            {std::chrono::steady_clock::now() - frameStart, pollEnd - pollStart, snapshotEnd - pollEnd,
             sceneEnd - sceneStart, rendererEnd - sceneEnd, recordEnd - recordStart, previousWait, commitMs, committed},
            sceneTimes, game ? &game->lastStepSamples() : nullptr);
        const auto revision=activeRuntime()?activeRuntime()->sceneRevision():0;
        if(gameplayFrame_%240==0 || revision!=sampledLevelRevision_){
            const auto& allocation=gpu_.allocator().statistics();
            azurerender::ResourceFrameSample sample;
            sample.frame=gameplayFrame_;sample.revision=revision;
            sample.workMs = cost.workMs;
            sample.waitMs = cost.waitMs;
            sample.physicsMaxMs=game && !game->lastStepSamples().empty()?*std::max_element(game->lastStepSamples().begin(),game->lastStepSamples().end()):0;
            sample.committed=revision!=sampledLevelRevision_;
            sample.commitMs=kernel_.levels?kernel_.levels->lastCommitMilliseconds():0;
            sample.loading=kernel_.levels && kernel_.levels->loading();
            sample.cachedCandidates=kernel_.levels?kernel_.levels->cachedCandidates():0;
            sample.requestGeneration=kernel_.levels?kernel_.levels->requestGeneration():0;
            sample.loadError=kernel_.levels?kernel_.levels->lastError():std::string();
            sample.buffers=allocation.liveBuffers;sample.images=allocation.liveImages;
            sample.bufferBytes=allocation.liveBufferBytes;sample.imageBytes=allocation.liveImageBytes;
            if(gameUiRenderer_){
                const auto ui=gameUiRenderer_->statistics();
                sample.uiActiveGeometry=ui.activeGeometry;sample.uiRetiredGeometry=ui.retiredGeometry;
                sample.uiBuffers=ui.buffers;
            }
            resourceFrameSamples_.record(sample);
            sampledLevelRevision_=revision;
        }
    }
    sync.advance();
}

void AzureRenderApp::pickPrimitive(const azurerender::SceneFrameData& frame, float u, float v) {
    selectedPrimitiveIndex_ = -1;
    const auto* sceneState = sceneRenderer_ ? sceneRenderer_->sceneState() : nullptr;
    const auto& camera = frame.camera.view;
    const float aspect = frame.projectionAspect();
    const auto ray = frame.renderSettings && !frame.renderSettings->cameraView
        ? azurerender::CameraPickRay{camera.position, pickRayDirection(camera.position, camera.target, u, v, aspect)}
        : azurerender::cameraPickRay(camera, u, v, aspect);
    if (applicationFrontend_->hasDocumentSession() && applicationFrontend_->pickProjectNode(sceneState, ray)) return;
    if (!sceneState) return;
    const auto hit = azurerender::closestPrimitive(*sceneState, ray);
    if (!hit || hit->index > std::numeric_limits<std::int32_t>::max()) return;
    selectedPrimitiveIndex_ = static_cast<std::int32_t>(hit->index);
    if (runOptions_.editorSession) {
        azurerender::RuntimeDiagnostics::instance().print(
            "editor",
            "Pick: primitive "
                + std::to_string(selectedPrimitiveIndex_)
                + " / "
                + std::to_string(sceneState->primitiveCount));
    }
}

void AzureRenderApp::updateHudBuffer(const std::size_t frameIndex) {
    hudVertexCounts_[frameIndex] = 0;
    if (!hudEnabled_ && !runOptions_.technicalSequence) return;

    azurerender::HudContent content;
    if (runOptions_.technicalSequence) {
        content.fade = technicalFrame_.fade;
        if (technicalFrame_.showTitle) {
            const auto& chapter = technicalFrame_.chapter();
            content.title = chapter.title;
            content.subtitle = chapter.subtitle;
            content.titleOpacity = technicalFrame_.titleOpacity;
        }
    }
    if (hudEnabled_ && (!runOptions_.technicalSequence || technicalFrame_.showPanel))
        content.panel = hudText();

    const auto extent = gpu_.output().extent;
    const auto& vertices = hudGeometry_.build(extent.width, extent.height, std::move(content));
    if (vertices.empty()) return;
    const VkDeviceSize bytes = sizeof(HudVertex) * vertices.size();
    const auto slice = uploadRing_.allocate(bytes);
    std::memcpy(slice.mapped, vertices.data(), bytes);
    hudVertexOffsets_[frameIndex] = slice.offset;
    hudVertexCounts_[frameIndex] = static_cast<std::uint32_t>(vertices.size());
}

std::string AzureRenderApp::hudText() const {
    constexpr std::array<const char*, 5> kDiagnosticNames = {
        "BEAUTY",
        "WORLD NORMAL",
        "INTERNAL OUTLINE",
        "SHADOW MAP",
        "DEPTH",
    };

    std::ostringstream text;
    text << "AZURERENDER VULKAN RENDERER\n"
         << "GPU  : " << printableHudText(gpu_.info().selectedGpuName, 46) << '\n'
         << "FRAME: " << gpu_.output().extent.width << 'X'
         << gpu_.output().extent.height
         << "  VIEW: " << kDiagnosticNames.at(effectiveRenderSettings_.diagnosticView)
         << "  STYLE: " << (effectiveRenderSettings_.stylizedLightingEnabled ? "ON" : "OFF")
         << "  OUTLINE: " << (effectiveRenderSettings_.innerOutlineEnabled ? "ON" : "OFF")
         << '\n';
    if (sceneRenderer_ != nullptr) {
        sceneRenderer_->appendHudText(text);
    }
    text << "TOON : RAMP V1 / 10 CLASSES  MASK "
         << std::fixed << std::setprecision(2) << effectiveRenderSettings_.styleMaskStrength
         << "  LEGACY THRESHOLD " << effectiveRenderSettings_.diffuseBandThreshold << '\n';
    applicationFrontend_->appendHud(text);
    if (gpuTiming_.samples > 0) {
        const double count = static_cast<double>(gpuTiming_.samples);
        text << "GPU MS: SHADOW "
             << gpuTiming_.shadowTotalMs / count
             << "  MAIN " << gpuTiming_.sceneTotalMs / count
             << "  OUTLINE " << gpuTiming_.postProcessTotalMs / count
             << "  TOTAL " << gpuTiming_.frameTotalMs / count;
    } else if (runOptions_.gpuTimingEnabled) {
        text << "GPU MS: WARMING UP";
    } else {
        text << "GPU MS: ENABLE WITH --HUD OR --GPU-TIMING";
    }
    return text.str();
}

void AzureRenderApp::recordView(const azurerender::ViewFrameInput& frameInput, azurerender::ViewRecording& recording) {
    auto& context = frameInput.context;
    azurerender::RenderGraph renderGraph;
    const auto result = renderPipeline_->renderFrame(frameInput, renderGraph);

    azurerender::ViewRecordingRequest request{};
    if (frameExecution_.usesSplitQueue()) {
        request.setCommandBuffer = [&](VkCommandBuffer next) {
            cameraTargets_.setCommandBuffer(next);
            applicationFrontend_->setViewCommandBuffer(next);
        };
    }
    request.scenePassCount = result.scenePassCount;
    if (context.gpuTimingEnabled) {
        request.timestamps.pool = timestampQueryPools_[gpu_.sync().slot()];
        request.timestamps.frameQueryCount = kTimestampQueryCount;
    }
    if (runOptions_.gpuPassTimingEnabled || (graphCapture_ && context.gpuTimingEnabled)) {
        request.timestamps.maximumTimedPasses = kMaximumTimedPasses;
        request.timestamps.passNames = &timestampPassNames_[gpu_.sync().slot()];
    }
    const auto previousLocal = graphCapture_ ? localReadReport_.recorded : 0;
    const auto metrics = frameExecution_.record(renderGraph, recording, std::move(request));
    if (graphCapture_ || !runOptions_.renderGraphOutput.empty()) {
        const auto cpuMs = context.gpuTimingEnabled || !graphCapture_ ? metrics.recordingMilliseconds :
            std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - recording.start()).count();
        auto snapshot = renderGraph.snapshot();
        if (!runOptions_.renderGraphOutput.empty()) {
            azurerender::writeRenderGraphReport(std::filesystem::u8path(runOptions_.renderGraphOutput),
                                               snapshot, frameExecution_.nextSubmission());
            runOptions_.renderGraphOutput.clear();
        }
        if (graphCapture_) {
            applicationFrontend_->captureGraph(gpu_.sync().slot(), std::move(snapshot), cpuMs,
                localReadReport_.recorded > previousLocal ? localReadReport_.recorded : 0);
        }
    }
    if (runOptions_.gpuTimingEnabled) submissionCounters_.recorded(metrics, recording.counters());
}
