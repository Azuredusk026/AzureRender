#include "render/DepthBarrierAspects.hpp"
#include "render/features/layered2d/Layered2DPost.hpp"
#include "app/SceneSamplingSettings.hpp"
#include "render/SceneRenderExtent.hpp"
#include "assets/AssetDeformation.hpp"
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
#include "runtime/AssetDatabase.hpp"
#include "runtime/ScreenBlur.hpp"
#include "scenes/BuiltinRendererCatalog.hpp"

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
    const double previousWait=submissionCounters_.frameSlotWaitMilliseconds+submissionCounters_.acquireMilliseconds
        +submissionCounters_.submitMilliseconds+submissionCounters_.presentMilliseconds;
    ++gameplayFrame_;
    if (runOptions_.gpuTimingEnabled) ++submissionCounters_.frameAttempts;
    auto& sync = gpu_.sync();
    const auto frameSlot = sync.slot();
    sync.wait();
    frameExecution_.retire(frameSlot);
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
        (effectiveRenderSettings_.antiAliasing == 3) != temporalRequested_ ||
        (effectiveRenderSettings_.antiAliasing == 4) != multisampleRequested_;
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
    synchronizeColorGradingLut(effectiveRenderSettings_);
    const azurerender::RenderFrameSnapshot frameSnapshot(frameData);
    if (sceneRenderer_ != nullptr) {
        sceneRenderer_->updateFrame(frameSnapshot.frame());
    }
    const auto rendererEnd = sampleTime();
    applicationFrontend_->updateGizmoScreenData();
    if (pendingPickRequested_) {
        pendingPickRequested_ = false;
        pickPrimitive(pendingPickX_, pendingPickY_);
    }
    // The frame fence retired this window's previous contents, so the ring
    // cursor restarts at the window base before any upload allocates.
    uploadRing_.beginFrame(static_cast<std::uint32_t>(frameSlot));
    updateHudBuffer(frameSlot);
    updateGameUi(frameData.deltaSeconds);
    const auto abandonRecording = [this] {
        captureReplay_.cancelUnsubmitted();
        frameExecution_.abandon();
        if(roomGlitchViews_)roomGlitchViews_->cancel(frameExecution_.nextSubmission());
        applicationFrontend_->cancelFrameViews();
        if(sceneRenderer_)sceneRenderer_->onFrameAbandoned();
        if(temporalReconstruction_)temporalReconstruction_->cancel();
    };
    std::chrono::steady_clock::time_point recordStart;
    try {
        const auto primary = frameExecution_.begin(frameSlot);
        recordStart = sampleTime();
        recordCommandBuffer(primary, imageIndex,
            readback, frameSnapshot.frame());
    } catch (...) {
        abandonRecording();
        throw;
    }

    const auto recordEnd = sampleTime();
    VkSubmitInfo submitInfo{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    std::chrono::steady_clock::time_point submitStart;
    try {
        sync.prepareSubmit(submitInfo, imageIndex);
        const auto fence = sync.fence();
        submitStart = std::chrono::steady_clock::now();
        frameExecution_.submit(submitInfo, fence);
    } catch (...) {
        // A reset fence may never signal and the acquire wait may be unconsumed.
        // Exit the frame loop. Cleanup waits for device idle and destroys both.
        abandonRecording();
        throw;
    }
    if (!runOptions_.runtimeReportPath.empty()) sceneUpscaling_.submitted(frameExecution_.submitted());
    if (readback) captureReplay_.submitted();
    if(roomGlitchViews_)roomGlitchViews_->submitted(frameExecution_.submitted());
    if(sceneRenderer_)sceneRenderer_->onFrameSubmitted(frameExecution_.submitted());
    if(temporalReconstruction_)temporalReconstruction_->commit(frameExecution_.submitted());
    applicationFrontend_->submitFrameViews();
    if (runOptions_.gpuTimingEnabled)
        submissionCounters_.submitMilliseconds += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - submitStart).count();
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
        ++submissionCounters_.completedCpuFrames;
        submissionCounters_.cpuFrameMilliseconds += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - frameStart).count();
        const double total=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-frameStart).count();
        const double wait=submissionCounters_.frameSlotWaitMilliseconds+submissionCounters_.acquireMilliseconds
            +submissionCounters_.submitMilliseconds+submissionCounters_.presentMilliseconds-previousWait;
        if(submissionCounters_.workSamplesMs.size()>=8192){
            submissionCounters_.workSamplesMs.pop_front();submissionCounters_.totalSamplesMs.pop_front();submissionCounters_.waitSamplesMs.pop_front();
            for(std::size_t count=0;count<submissionCounters_.physicsStepCounts.front();++count)submissionCounters_.physicsSamplesMs.pop_front();
            submissionCounters_.physicsStepCounts.pop_front();
            submissionCounters_.workStagesMs.pop_front();
            submissionCounters_.sceneFrameTimesMs.pop_front();
            submissionCounters_.levelPollTimesMs.pop_front();
        }
        submissionCounters_.totalSamplesMs.push_back(total);submissionCounters_.waitSamplesMs.push_back(wait);
        const double work = std::max(0.0, total - wait);
        submissionCounters_.workSamplesMs.push_back(work);
        const auto ms = [](auto elapsed) {
            return std::chrono::duration<double, std::milli>(elapsed).count();
        };
        // These spans exclude the fence, acquire, submit and present calls.
        const double poll = ms(pollEnd - pollStart);
        const double snapshot = ms(snapshotEnd - pollEnd);
        const double scene = ms(sceneEnd - sceneStart);
        const double renderer = ms(rendererEnd - sceneEnd);
        const double record = ms(recordEnd - recordStart);
        const double other = work - (poll + snapshot + scene + renderer + record);
        submissionCounters_.workStagesMs.push_back({poll, snapshot, scene, renderer, record, other});
        // Keep the original six columns. Subtract nested spans only on successful commits.
        const double preload = submissionCounters_.preloadMs;
        const double prepare = committed ? submissionCounters_.rendererCommitMs : 0;
        const double fallback = committed ? submissionCounters_.rendererFallbackMs : 0;
        submissionCounters_.levelPollTimesMs.push_back({
            preload, commitMs - prepare, prepare - fallback, fallback, poll - commitMs - preload});
        double remainder = scene;
        for (std::size_t i = 0; i + 1 < sceneTimes.size(); ++i) remainder -= sceneTimes[i];
        sceneTimes.back() = std::max(0.0, remainder);
        submissionCounters_.sceneFrameTimesMs.push_back(sceneTimes);
        auto* game=activeGame();
        submissionCounters_.physicsStepCounts.push_back(game?game->lastStepSamples().size():0);
        if(game)for(double sample:game->lastStepSamples())submissionCounters_.physicsSamplesMs.push_back(sample);
        const auto revision=activeRuntime()?activeRuntime()->sceneRevision():0;
        if(gameplayFrame_%240==0 || revision!=sampledLevelRevision_){
            const auto& allocation=gpu_.allocator().statistics();
            azurerender::ResourceFrameSample sample;
            sample.frame=gameplayFrame_;sample.revision=revision;
            sample.workMs=std::max(0.0,total-wait);sample.waitMs=wait;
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




void AzureRenderApp::pickPrimitive(
    const float viewportX,
    const float viewportY) {
    selectedPrimitiveIndex_ = -1;
    const azurerender::RendererSceneState* sceneState =
        sceneRenderer_ != nullptr ? sceneRenderer_->sceneState() : nullptr;
    const auto makePickRay = [&] {
        const float aspect = static_cast<float>(renderExtent_.width)
            / static_cast<float>(renderExtent_.height);
        if (effectiveRenderSettings_.cameraView) {
            return azurerender::cameraPickRay(*effectiveRenderSettings_.cameraView, viewportX, viewportY, aspect);
        }
        return azurerender::CameraPickRay{
            cameraPosition_, pickRayDirection(cameraPosition_, cameraTarget_, viewportX, viewportY, aspect)};
    };
    if(applicationFrontend_->hasDocumentSession() && applicationFrontend_->pickProjectNode(sceneState,makePickRay()))return;
    if (sceneState == nullptr || sceneState->asset == nullptr
        || sceneState->modelMatrix == nullptr) {
        return;
    }
    const LoadedAsset& asset = *sceneState->asset;
    if (asset.indices.empty() || asset.vertices.empty()) {
        return;
    }
    Matrix4 currentModel{};
    std::memcpy(currentModel.data(), sceneState->modelMatrix, sizeof(Matrix4));
    // The pick ray uses the same camera and aspect ratio as rendering.
    const auto ray = makePickRay();
    const auto& direction = ray.direction;
    float bestDistance = std::numeric_limits<float>::max();
    for (std::size_t primitiveIndex = 0;
         primitiveIndex < asset.primitives.size();
         ++primitiveIndex) {
        const AssetPrimitive& primitive = asset.primitives[primitiveIndex];
        for (std::uint32_t offset = 0; offset + 2 < primitive.indexCount;
             offset += 3) {
            const std::uint32_t i0 =
                asset.indices[primitive.firstIndex + offset];
            const std::uint32_t i1 =
                asset.indices[primitive.firstIndex + offset + 1];
            const std::uint32_t i2 =
                asset.indices[primitive.firstIndex + offset + 2];
            const Vector3 v0 = transformPosition(
                currentModel, asset.vertices[i0].position);
            const Vector3 v1 = transformPosition(
                currentModel, asset.vertices[i1].position);
            const Vector3 v2 = transformPosition(
                currentModel, asset.vertices[i2].position);
            // Möller–Trumbore 求交(纯函数,可单测)。
            const float distance = rayTriangleDistance(
                ray.origin, direction, v0, v1, v2);
            if (distance > 0.0F && distance < bestDistance) {
                bestDistance = distance;
                selectedPrimitiveIndex_ =
                    static_cast<std::int32_t>(primitiveIndex);
            }
        }
    }
    if (selectedPrimitiveIndex_ >= 0
        && runOptions_.editorSession != nullptr) {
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

void AzureRenderApp::recordCommandBuffer(
    VkCommandBuffer commandBuffer,
    const std::uint32_t imageIndex,
    const VkBuffer screenshotBuffer,
    const azurerender::SceneFrameData& frame) {
    const auto recordingStart = std::chrono::steady_clock::now();
    GroundGridUniform grid{};
    applicationFrontend_->configureGrid(grid);
    auto& gridBuffer=groundGridUniforms_.at(imageIndex);
    std::memcpy(gridBuffer.mapped,&grid,sizeof(grid));gpu_.allocator().flush(gridBuffer,0,sizeof(grid));
    azurerender::RenderContext sceneContext;
    buildRenderContext(sceneContext,frame.renderSettings,frame.sceneSnapshot.get(),false);
    sceneContext.currentFrame = static_cast<std::uint32_t>(gpu_.sync().slot());
    sceneContext.imageIndex = imageIndex;
    sceneContext.commandBuffer = commandBuffer;
    sceneContext.localReadReport = &localReadReport_;
    azurerender::rhi::VulkanCommandRecorder commandRecorder(commandBuffer, false, rhi_->dynamicRenderingCommands());
    sceneContext.commands = &commandRecorder;
    sceneContext.sceneFramebuffer = sceneMultisampling_?sceneMultisampling_->framebuffer(sceneContext.currentFrame):swapchainFramebuffers_[imageIndex];
    if(!sceneMultisampling_){
        sceneContext.sceneDepthImage=depthImages_[imageIndex].image;sceneContext.sceneDepthView=depthImageViews_[imageIndex];
        sceneContext.sceneColorImages={sceneColorImages_[imageIndex].image,normalImages_[imageIndex].image,displayMaskImages_[imageIndex].image};
        sceneContext.sceneColorViews={sceneColorImageViews_[imageIndex],normalImageViews_[imageIndex],displayMaskImageViews_[imageIndex]};
        sceneContext.sceneDepthAttachmentView=materialStencil_ ? depthStencilViews_[imageIndex] : depthImageViews_[imageIndex];
    }
    if (timestampActive()) {
        sceneContext.timestampQueryPool =
            timestampQueryPools_[gpu_.sync().slot()];
    }
    sceneContext.gpuTimingEnabled = timestampActive();
    // Submission counters ride along with GPU timing so a performance baseline
    // run also reports CPU-side submission cost without a separate flag.
    azurerender::SceneSubmissionCounters frameCounters;
    if (runOptions_.gpuTimingEnabled) {
        sceneContext.submissionCounters = &frameCounters;
    }
    azurerender::RenderGraph graph;
    const auto importAttachment = [&](const char* name, VkImage image, VkImageAspectFlags aspect, VkImageView view=VK_NULL_HANDLE) {
        azurerender::rhi::ImageBarrierDesc state{};
        state.image = image;
        state.aspectMask = aspect;
        return graph.importImage(name, state, view);
    };
    azurerender::SceneGraphResources resources{
        importAttachment("scene-color", sceneColorImages_[imageIndex].image, VK_IMAGE_ASPECT_COLOR_BIT, sceneColorImageViews_[imageIndex]),
        importAttachment("scene-depth", depthImages_[imageIndex].image,
            azurerender::depthBarrierAspects(depthFormat_),
            depthImageViews_[imageIndex]),
        importAttachment("scene-normal", normalImages_[imageIndex].image, VK_IMAGE_ASPECT_COLOR_BIT, normalImageViews_[imageIndex]),
        importAttachment("shadow-map", shadowImage_.image, azurerender::depthBarrierAspects(shadowFormat_))};
    resources.displayMask=importAttachment("display-mask",displayMaskImages_[imageIndex].image,VK_IMAGE_ASPECT_COLOR_BIT);
    azurerender::rhi::ImageBarrierDesc outputState{};
    outputState.image = gpu_.output().images[imageIndex];
    // Match the attachment's final layout before a capture transitions the output.
    outputState.newLayout = gpu_.presentationOutputLayout();
    outputState.dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    outputState.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    const auto output = graph.importImage("output", outputState);
    azurerender::rhi::VulkanCommandRecorder serialSceneRecorder(commandBuffer, true, rhi_->dynamicRenderingCommands());
    if (frameExecution_.serialRecording()) sceneContext.commands = &serialSceneRecorder;
    bool temporalReady=false;std::array<azurerender::RenderGraph::ResourceId,2> temporalMotion{};
    if(temporalReconstruction_&&sceneRenderer_&&sceneRenderer_->capabilities().supportsMotionVectors){
        temporalMotion=temporalReconstruction_->importMotion(graph,"main");resources.motion=temporalMotion[0];resources.motionSurfaceDepth=temporalMotion[1];
        const auto* rendererState=sceneRenderer_->sceneState();
        if(rendererState&&rendererState->temporalFrame){temporalReconstruction_->prepare(*rendererState->temporalFrame,sceneContext.currentFrame,imageIndex);temporalReady=true;}
        else temporalReconstruction_->cancel();
    }
    auto sceneResources=resources;
    graph.offerDepthHistory(resources.shadow, frameExecution_.submitted());
    const float seconds = static_cast<float>(frame.timeSeconds);
    const auto* runtime = activeRuntime();
    const auto* world = runtime && effectiveRenderSettings_.diagnosticView == 0 ? &runtime->world() : nullptr;
    const auto* assets = world ? activeAssets() : nullptr;
    const auto effects = screenEffects_.resolve(world, assets, seconds);
    std::optional<azurerender::RenderGraph::ResourceId> opaqueColor;
    std::array<azurerender::RenderGraph::ResourceId,3> multisampleSources{};
    if(sceneMultisampling_){multisampleSources=sceneMultisampling_->importSources(graph,sceneContext.currentFrame,"main-samples");
        sceneResources.color=multisampleSources[0];sceneResources.depth=multisampleSources[1];sceneResources.normal=multisampleSources[2];
        sceneResources.displayMask=sceneMultisampling_->importDisplayMaskSource(graph,sceneContext.currentFrame,"main-samples");}
    if (sceneRenderer_ != nullptr) sceneRenderer_->registerPasses(graph, sceneResources, sceneContext);
    if (effects.blackout) {
        const auto& registered = graph.resources();
        const auto found = std::find_if(registered.begin(), registered.end(), [](const auto& resource) {
            return resource.name == azurerender::kCameraOpaqueColorResource && resource.initial.image;
        });
        if (found != registered.end())
            opaqueColor = static_cast<azurerender::RenderGraph::ResourceId>(found - registered.begin());
    }
    if (opaqueColor) {
        if (!assets) throw std::logic_error("Blackout requires the active room asset database");
        const auto ramp = assets->resolveReference(effects.blackout->ramp);
        const auto timeline = assets->resolveReference(effects.blackout->timeline);
        if (!screenBlackout_ || !screenBlackout_->matches(ramp, timeline)) {
            VkPhysicalDeviceProperties properties{};
            vkGetPhysicalDeviceProperties(gpu_.info().physicalDevice, &properties);
            auto candidate = std::make_unique<azurerender::ScreenBlackoutGpu>(*rhi_, postProcessRenderPass_,
                static_cast<std::uint32_t>(kMaxFramesInFlight), resourceLocator_.shaderDirectory(), ramp, timeline,
                properties.vendorID == 0x10DE);
            if (screenBlackout_) vkCheck(vkDeviceWaitIdle(gpu_.info().device), "vkDeviceWaitIdle(replace screen blackout)");
            screenBlackout_ = std::move(candidate);
        }
        screenBlackout_->bindOpaqueColor(sceneContext.currentFrame, graph.resources().at(*opaqueColor).initial.image,
            sceneContext.sceneColorFormat, screenAttachmentSampler_);
    }
    if(sceneMultisampling_)sceneMultisampling_->schedule(graph,sceneContext.currentFrame,imageIndex,multisampleSources,{resources.color,resources.depth,resources.normal},"main-multisample-resolve",
        std::array<azurerender::RenderGraph::ResourceId,2>{sceneResources.displayMask,resources.displayMask});
    auto displayMaskForGrade=resources.displayMask;
    float displayMaskSelector=1;
    if(temporalReady){
        const auto resolvedMask=temporalReconstruction_->schedule(graph,resources.color,resources.depth,temporalMotion,"main",resources.displayMask);
        if(resolvedMask){displayMaskForGrade=*resolvedMask;displayMaskSelector=2.F+temporalReconstruction_->preparedDisplayMaskIndex();}
    }
    applicationFrontend_->scheduleFrameViews(graph,frame,sceneContext);
    std::optional<azurerender::RenderViewSample> glitchInput;
    if (effects.glitch && effects.glitch->cameraActive) {
        if (!sceneRenderer_ || !frame.sceneSnapshot)
            throw std::logic_error("Screen glitch requires an active scene view");
        auto camera = frame.camera.view;
        camera.referenceCalibration.reset();
        camera.projection = azurerender::CameraProjectionKind::Perspective;
        camera.projectionOffsetX = camera.projectionOffsetY = 0.F;
        camera.fov = effects.glitch->fieldOfView * .017453292519943295F;
        camera.nearPlane = effects.glitch->nearPlane;
        camera.farPlane = effects.glitch->farPlane;
        if (!(camera.fov > 0.F && camera.fov < 3.141592654F && camera.nearPlane > 0.F
              && std::isfinite(camera.farPlane) && camera.farPlane > camera.nearPlane))
            throw std::invalid_argument("Screen glitch camera projection is invalid");
        if (!roomGlitchViews_) {
            auto context=sceneContext;
            context.scene=*frame.sceneSnapshot;
            roomGlitchViews_=createRoomGlitchView(context,std::string(sceneRenderer_->name()),roomGlitchView_,false);
        }
        roomGlitchViews_->setCamera(roomGlitchView_, camera);
    }
    if (roomGlitchViews_) {
        roomGlitchViews_->complete(frameExecution_.completed());
        roomGlitchViews_->schedule(graph, frame, sceneContext, frameExecution_.nextSubmission());
        if (effects.glitch && effects.glitch->ratio > 0)
            glitchInput = roomGlitchViews_->sampleForGraph(roomGlitchView_, graph, frameExecution_.nextSubmission());
    }
    if (glitchInput) {
        if (!assets) throw std::logic_error("Screen glitch requires the active room asset database");
        const auto timeline = assets->resolveReference(effects.glitch->timeline);
        const std::initializer_list<azurerender::ScreenEffectTexture> textures{{timeline, {64, 1}, VK_FILTER_LINEAR}};
        if (!screenGlitch_ || !screenGlitch_->matches(textures)) {
            auto effect = std::make_unique<azurerender::ScreenEffectGpu>(*rhi_, postProcessRenderPass_,
                gpu_.output().format, renderExtent_, static_cast<std::uint32_t>(kMaxFramesInFlight), screenAttachmentSampler_,
                resourceLocator_.shaderDirectory() / "opening_glitch.frag.spv", textures,
                azurerender::ScreenEffectGpu::InputMode::ExternalBlend);
            if (screenGlitch_) vkCheck(vkDeviceWaitIdle(gpu_.info().device), "vkDeviceWaitIdle(replace screen glitch)");
            screenGlitch_ = std::move(effect);
        }
        screenGlitch_->bindInput(sceneContext.currentFrame, glitchInput->view);
    }
    if (effects.signal) {
        if (!assets) throw std::logic_error("Screen signal requires the active asset database");
        const auto& layer = *effects.signal;
        const std::initializer_list<azurerender::ScreenEffectTexture> textures{
            {assets->resolveReference(layer.ramp), {32, 32}, VK_FILTER_NEAREST},
            {assets->resolveReference(layer.ramp2), {32, 32}, VK_FILTER_NEAREST},
            {assets->resolveReference(layer.flow), {32, 18}, VK_FILTER_NEAREST, VK_FORMAT_R8G8B8A8_SRGB, true},
            {assets->resolveReference(layer.timeline), {64, 1}, VK_FILTER_LINEAR}};
        if (!screenSignal_ || !screenSignal_->matches(textures)) {
            auto effect = std::make_unique<azurerender::ScreenEffectGpu>(*rhi_, postProcessRenderPass_,
                gpu_.output().format, renderExtent_, static_cast<std::uint32_t>(kMaxFramesInFlight),
                screenAttachmentSampler_, resourceLocator_.shaderDirectory() / "signal_noise.frag.spv",
                textures, azurerender::ScreenEffectGpu::InputMode::AdditiveTextures);
            if (screenSignal_) vkCheck(vkDeviceWaitIdle(gpu_.info().device), "vkDeviceWaitIdle(replace screen signal)");
            screenSignal_ = std::move(effect);
        }
    }
    const auto layers = gameUi_ ? gameUi_->layers() : layeredPreview_;
    const bool flat = layers && effectiveRenderSettings_.layered.view != 6;
    const auto presentationTime = frame.simulationPresentationSeconds.value_or(frame.timeSeconds);
    const auto* layerState = gameUi_ ? &gameUi_->layeredState() : layeredPreviewSample_.get();
    const float clock = static_cast<float>(flat && !gameUi_
        ? layeredPreviewSeconds_.value_or(presentationTime) : presentationTime);
    const float effectTime = flat && layerState ? layerState->seconds.value_or(clock) : clock;
    if (layered2D_ && !layered2D_->matches(layers)) {
        vkCheck(vkDeviceWaitIdle(gpu_.info().device), "vkDeviceWaitIdle(replace 2D layers)");
        layered2D_.reset();
    }
    if (flat && !effectiveRenderSettings_.diagnosticView) {
        if (!layered2D_) {
            const auto path = gameUi_ ? std::filesystem::u8path(gameUiPath_) : layeredPreviewPath_;
            layered2D_ = std::make_unique<azurerender::Layered2D>(sceneContext, layers, path.parent_path());
        }
        static const azurerender::Layered2DState defaults;
        layered2D_->schedule(graph, resources, sceneContext, effectiveRenderSettings_,
                             layerState ? *layerState : defaults, effectTime);
    }
    auto lens = effectiveRenderSettings_.lens;
    const bool uniformBlur = azurerender::applyScreenBlur(world, lens);
    if (lens.active() && !effectiveRenderSettings_.diagnosticView && (!flat || !effectiveRenderSettings_.layered.view)) {
        if (!screenLens_) screenLens_ = std::make_unique<azurerender::ScreenLens>(sceneContext);
        const auto& camera = frame.camera.view;
        screenLens_->schedule(graph, resources, sceneContext, lens, effectTime, camera.nearPlane, camera.farPlane,
                              camera.projection == azurerender::CameraProjectionKind::Orthographic, flat || uniformBlur);
    }
    const auto scenePassCount = graph.passes().size();
    const float bloomStrength = effectiveRenderSettings_.bloom.enabled &&
        !(qa_.effect.name == "bloom" && !qa_.effectEnabled()) ? effectiveRenderSettings_.bloom.strength : 0.F;
    azurerender::BloomPyramid::Inputs bloom;
    if (bloomPyramid_ && bloomStrength > 0.F)
        bloom = bloomPyramid_->schedule(graph, imageIndex, resources.color, effectiveRenderSettings_.bloom.threshold,
                                        effectiveRenderSettings_.bloom.softKnee);
    bloomAppliedLevels_ = bloom.count;
    const auto gradeIndex = imageIndex + (bloom.count ? sceneColorImageViews_.size() : 0);
    const bool showcaseDisplay = qa_.showcase;
    const auto format = gpu_.output().format;
    const bool encodeSrgb = format != VK_FORMAT_B8G8R8A8_SRGB && format != VK_FORMAT_R8G8B8A8_SRGB;
    using Display = azurerender::DisplayPipelines;
    const auto drawGrade = [&] {
        Display::Grade grade{colorGradingLut_->dimension(), colorGradingLut_->inputDomain(),
                             showcaseDisplay ? 0.F : displayMaskSelector, encodeSrgb};
        if (previewBloomOnly_) grade.bloom = Display::Bloom::Isolated;
        if (qa_.effect.name == "bloom") {
            if (qa_.state == "isolation") grade.bloom = Display::Bloom::Isolated;
            else if (!qa_.effectEnabled()) grade.bloom = Display::Bloom::Disabled;
        }
        grade.bloomLevels = bloom.count;
        grade.bloomSpread = bloomSpread_;
        grade.wideBloom = bloomPyramid_ && bloomPyramid_->wide();
        displayPipelines_->recordGrade(commandRecorder, postProcessDescriptorSets_[gradeIndex],
                                       effectiveRenderSettings_, grade);
    };
    const auto gradeInputs=[&](auto pass) {
        bloom.sample(graph, pass);
        graph.use(pass,resources.color,azurerender::RenderGraphUsage::Sampled,false);
        graph.use(pass,resources.depth,azurerender::RenderGraphUsage::Sampled,false);
        graph.use(pass,resources.normal,azurerender::RenderGraphUsage::Sampled,false);
        graph.use(pass,displayMaskForGrade,azurerender::RenderGraphUsage::Sampled,false);
        graph.use(pass,resources.shadow,azurerender::RenderGraphUsage::Sampled,false);
    };
    auto* spatial=showcaseDisplay ? nullptr : spatialAntiAliasing_.at(imageIndex).get();
    const int displayMode=spatial ? azurerender::spatialAntiAliasingMode(
        effectiveRenderSettings_.antiAliasing, temporalReady, sceneMultisampling_ != nullptr,
        effectiveRenderSettings_.msaaEdgeFilter) : 0;
    auto* upscaleTrace=runOptions_.runtimeReportPath.empty() ? nullptr : sceneUpscaling_.begin(
        sceneRenderExtent_,renderExtent_,effectiveRenderSettings_.scalePercent,displayMode,
        spatial!=nullptr,effectiveRenderSettings_.diagnosticView!=0);
    std::optional<std::uint32_t> linearDisplay;
    if (spatial) {
        linearDisplay=importAttachment("linear-display",spatial->inputImage().image,VK_IMAGE_ASPECT_COLOR_BIT);
        const auto gradePass=graph.addPass("post-process-grade", [&] {
            commandRecorder.beginFullExtentPass({spatial->inputPass(), spatial->inputFramebuffer(),
                                                 sceneRenderExtent_, {}});
            drawGrade();
            commandRecorder.endRenderPass();
        });
        gradeInputs(gradePass);
        graph.attachment(gradePass,*linearDisplay,azurerender::RenderGraphUsage::ColorAttachment,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        *linearDisplay=spatial->prepareDisplay(graph,*linearDisplay,displayMode,effectiveRenderSettings_.diagnosticView!=0,upscaleTrace);
    }
    const auto beginDisplayPass = [&] {
        commandRecorder.beginFullExtentPass({postProcessRenderPass_, postProcessFramebuffers_[imageIndex],
                                             renderExtent_, {}});
    };
    const auto drawDisplay = [&] {
        if (spatial) {
            spatial->resolve(commandRecorder,displayMode,
                encodeSrgb, effectiveRenderSettings_.diagnosticView != 0,upscaleTrace);
        } else {
            drawGrade();
        }
    };
    const auto displayInputs = [&](auto pass) {
        if (linearDisplay) graph.use(pass, *linearDisplay, azurerender::RenderGraphUsage::Sampled, false);
        else gradeInputs(pass);
    };
    auto displayTarget = output;
    const auto displayLayout = editorUiEnabled_ ? VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL : gpu_.presentationOutputLayout();
    const azurerender::FrameHoldView holdView{
        runtime ? runtime->sceneRevision() : 0, renderExtent_.width, renderExtent_.height,
        reinterpret_cast<std::uintptr_t>(runtime)};
    const auto holdAction = screenFrameHold_.plan(effects.frameHold, holdView);
    const bool captureHold = holdAction == azurerender::FrameHoldAction::Capture;
    const bool replayHold = holdAction == azurerender::FrameHoldAction::Replay;
    std::optional<azurerender::RenderGraph::ResourceId> heldColor;
    if (captureHold || replayHold) {
        if (!heldScreen_) {
            heldScreen_ = std::make_unique<azurerender::ScreenEffectGpu>(*rhi_, postProcessRenderPass_,
                gpu_.output().format, renderExtent_, 1, screenAttachmentSampler_,
                resourceLocator_.shaderDirectory() / "temporal_copy.frag.spv",
                std::initializer_list<azurerender::ScreenEffectTexture>{});
        }
        azurerender::rhi::ImageBarrierDesc heldState{};
        heldState.image = heldScreen_->inputImage(0);
        heldState.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        if (heldScreenReady_) {
            heldState.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
            heldState.dstStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
            heldState.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
        }
        heldColor = graph.importImage("held-scene-color", heldState);
        heldScreenSubmission_ = frameExecution_.nextSubmission();
    } else if (heldScreen_ && heldScreenSubmission_ <= frameExecution_.completed()) {
        heldScreen_.reset();
        heldScreenReady_ = false;
    }
    const auto displayImage = editorUiEnabled_ ? editorViewportImages_[imageIndex].image : gpu_.output().images[imageIndex];
    if (editorUiEnabled_ && (effects.chromatic || effects.move || heldColor))
        displayTarget = importAttachment("viewport-display-color", displayImage, VK_IMAGE_ASPECT_COLOR_BIT);
    const auto copyDisplay = [&](const char* name, VkImage destination, azurerender::RenderGraph::ResourceId target) {
        const auto copy = graph.addCommandPass(name,
            [displayImage, destination, extent = renderExtent_](azurerender::rhi::ICommandRecorder& commands) {
                commands.copyColorImage(displayImage, destination, extent);
            });
        graph.use(copy, displayTarget, azurerender::RenderGraphUsage::TransferSrc, false);
        graph.use(copy, target, azurerender::RenderGraphUsage::TransferDst, true);
    };
    std::optional<azurerender::RenderGraph::ResourceId> chromaticInput;
    std::optional<azurerender::RenderGraph::ResourceId> movementInput;
    const float width = static_cast<float>(renderExtent_.width);
    const float height = static_cast<float>(renderExtent_.height);
    const auto drawChromatic = [&] {
        screenChromatic_->record(commandRecorder, sceneContext.currentFrame,
                                 {seconds, effects.chromatic->ratio, effects.chromatic->unstable,
                                  effects.chromatic->filamentScale, effects.chromatic->rage, width, height,
                                  encodeSrgb ? 1.F : 0.F});
    };
    if (effects.chromatic || effects.move) {
        if (!assets) throw std::logic_error("Opening effects require the active room asset database");
        const auto prepareColor = graph.addPass("post-process-display-color", [&] {
            beginDisplayPass();
            drawDisplay();
            commandRecorder.endRenderPass();
        });
        displayInputs(prepareColor);
        graph.attachment(prepareColor, displayTarget, azurerender::RenderGraphUsage::ColorAttachment, displayLayout);

        const auto captureInput = [&](auto& gpu, const char* shader,
                                      std::initializer_list<azurerender::ScreenEffectTexture> textures,
                                      const char* imageName, const char* copyName, const char* targetName) {
            if (!gpu || !gpu->matches(textures)) {
                auto candidate = std::make_unique<azurerender::ScreenEffectGpu>(*rhi_, postProcessRenderPass_,
                    gpu_.output().format, renderExtent_, static_cast<std::uint32_t>(kMaxFramesInFlight),
                    screenAttachmentSampler_, resourceLocator_.shaderDirectory() / shader, textures);
                if (gpu) vkCheck(vkDeviceWaitIdle(gpu_.info().device), "vkDeviceWaitIdle(replace screen effect)");
                gpu = std::move(candidate);
            }
            const auto destination = gpu->inputImage(sceneContext.currentFrame);
            const auto input = importAttachment(imageName, destination, VK_IMAGE_ASPECT_COLOR_BIT);
            copyDisplay(copyName, destination, input);
            const auto reuseTarget = graph.addPass(targetName);
            graph.use(reuseTarget, displayTarget, azurerender::RenderGraphUsage::ColorAttachment, true);
            return input;
        };
        if (effects.chromatic) {
            const std::initializer_list<azurerender::ScreenEffectTexture> textures{
                {assets->resolveReference(effects.chromatic->noise), {256, 256}, VK_FILTER_LINEAR},
                {assets->resolveReference(effects.chromatic->timeline), {64, 1}, VK_FILTER_LINEAR}};
            chromaticInput = captureInput(screenChromatic_, "opening_chromatic.frag.spv", textures,
                "chromatic-screen-source", "post-process-chromatic-source", "post-process-chromatic-target");
        }
        if (effects.move) {
            if (chromaticInput) {
                const auto tint = graph.addPass("post-process-chromatic", [&] {
                    beginDisplayPass();
                    drawChromatic();
                    commandRecorder.endRenderPass();
                });
                graph.use(tint, *chromaticInput, azurerender::RenderGraphUsage::Sampled, false);
                graph.attachment(tint, displayTarget, azurerender::RenderGraphUsage::ColorAttachment, displayLayout);
            }
            if (!screenMove_) {
                VkPhysicalDeviceProperties properties{};
                vkGetPhysicalDeviceProperties(gpu_.info().physicalDevice, &properties);
                screenMovePrecedingBand_ = properties.vendorID == 0x10DE;
            }
            const std::initializer_list<azurerender::ScreenEffectTexture> textures{
                {assets->resolveReference(effects.move->bands),
                 {1, 32},
                 VK_FILTER_NEAREST,
                 VK_FORMAT_R8G8B8A8_UNORM},
                {assets->resolveReference(effects.move->instability), {64, 1}, VK_FILTER_LINEAR},
                {assets->resolveReference(effects.move->flow),
                 {32, 18},
                 VK_FILTER_NEAREST,
                 VK_FORMAT_R8G8B8A8_SRGB,
                 true},
                {assets->resolveReference(effects.move->timeline), {32, 1}, VK_FILTER_NEAREST}};
            movementInput = captureInput(screenMove_, "opening_screen_move.frag.spv", textures,
                "movement-screen-source", "post-process-movement-source", "post-process-movement-target");
        }
    }
    const auto composite = graph.addPass("post-process-hud", [&] {
        beginDisplayPass();
        if (replayHold) {
            heldScreen_->record(commandRecorder, 0, {});
            if (upscaleTrace) upscaleTrace->replay=true;
            commandRecorder.endRenderPass();
            return;
        }
        if (movementInput) {
            screenMove_->record(commandRecorder, sceneContext.currentFrame, {seconds, effects.move->ratio,
                effects.move->speed, effects.move->unstable, width, height, screenMovePrecedingBand_ ? 1.F : 0.F});
        } else if (chromaticInput) {
            drawChromatic();
        } else {
            drawDisplay();
        }
        if (glitchInput) {
            std::array<float, 12> values{seconds,
                                         effects.glitch->ratio,
                                         effects.glitch->length,
                                         effects.glitch->dotScale,
                                         effects.glitch->speed,
                                         effects.glitch->unstable};
            if (glitchVendorId_ == 0x8086) {
                const float step = std::floor(seconds * effects.glitch->speed);
                values[6] = step * 12.9898F + step * 78.233002F;
                values[7] = 1.F;
            }
            const std::array<std::uint32_t,4> sampling{renderExtent_.width,renderExtent_.height,0,
                glitchVendorId_ == 0x10DE ? 1u : 0u};
            std::memcpy(values.data()+8,sampling.data(),sizeof(sampling));
            screenGlitch_->record(commandRecorder,sceneContext.currentFrame,values);
        }
        if (opaqueColor) {
            const azurerender::ScreenBlackoutParameters values{
                effects.blackout->ratio,    effects.blackout->blind,       effects.blackout->unstable,
                effects.blackout->length,   effects.blackout->dotScale,    effects.blackout->speed,
                effects.blackout->blindTop, effects.blackout->blindBottom,
            };
            screenBlackout_->record(commandRecorder, sceneContext.currentFrame, renderExtent_,
                                    static_cast<float>(frame.timeSeconds), values);
        }
        if (effects.noiseOpacity > 0)
            displayPipelines_->recordNoise(commandRecorder, effects.noiseOpacity, seconds, renderExtent_);
        if (effects.signal)
            screenSignal_->record(commandRecorder, sceneContext.currentFrame, effects.signal->parameters(seconds));
        if (!captureHold) {
            const auto slot = gpu_.sync().slot();
            if ((hudEnabled_ || runOptions_.technicalSequence) && hudVertexCounts_[slot] > 0)
                displayPipelines_->recordHud(commandRecorder, uploadRing_.buffer(), hudVertexOffsets_[slot],
                                             hudVertexCounts_[slot]);
            if (gameUiRenderer_ && gameUi_) {
                const auto before = gameUiRenderer_->drawCalls();
                gameUiRenderer_->record(commandRecorder);
                uiDrawCalls_ += gameUiRenderer_->drawCalls() - before;
            }
        }
        commandRecorder.endRenderPass();
    });
    const auto effectInput = movementInput ? movementInput : chromaticInput;
    if (replayHold) {
        graph.use(composite, *heldColor, azurerender::RenderGraphUsage::Sampled, false);
        graph.attachment(composite, displayTarget, azurerender::RenderGraphUsage::ColorAttachment, displayLayout);
    } else if (effectInput) {
        graph.use(composite, *effectInput, azurerender::RenderGraphUsage::Sampled, false);
        graph.attachment(composite, displayTarget, azurerender::RenderGraphUsage::ColorAttachment, displayLayout);
    } else {
        displayInputs(composite);
        if (captureHold && editorUiEnabled_)
            graph.attachment(composite, displayTarget, azurerender::RenderGraphUsage::ColorAttachment, displayLayout);
        else graph.write(composite, output);
    }
    if (opaqueColor) graph.use(composite,*opaqueColor,azurerender::RenderGraphUsage::Sampled,false);
    if (glitchInput) graph.use(composite,glitchInput->resource,azurerender::RenderGraphUsage::Sampled,false);
    if (captureHold) {
        copyDisplay("hold-scene-color", heldScreen_->inputImage(0), *heldColor);
        const auto ready = graph.addPass("held-scene-color-ready");
        graph.use(ready, *heldColor, azurerender::RenderGraphUsage::Sampled, false);
        screenFrameHold_.captured(holdView);
        heldScreenReady_ = true;
    }
    const auto editor = graph.addPass("editor-ui", [&] {
        applicationFrontend_->recordInterface(commandBuffer,imageIndex);
    });
    if ((effectInput || heldColor) && editorUiEnabled_)
        graph.use(editor, displayTarget, azurerender::RenderGraphUsage::Sampled, false);
    graph.write(editor, output);
    const auto capture = graph.addPass("capture", [&] {
        if (sceneContext.gpuTimingEnabled)
            commandRecorder.writeTimestamp(timestampQueryPools_[gpu_.sync().slot()], 3, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT);
        if (screenshotBuffer != VK_NULL_HANDLE)
            commandRecorder.copyImageToBuffer(gpu_.output().images[imageIndex], screenshotBuffer, gpu_.output().extent);
    });
    if (screenshotBuffer != VK_NULL_HANDLE) {
        graph.use(capture, output, azurerender::RenderGraphUsage::TransferSrc, false);
    } else {
        graph.read(capture, output);
    }
    if (gpu_.usesWindowSurface() && (screenshotBuffer != VK_NULL_HANDLE || captureHold)) {
        const auto present = graph.addPass("present");
        graph.use(present, output, azurerender::RenderGraphUsage::Present, false);
        graph.dependsOn(present, capture);
    }
    azurerender::ViewRecordingRequest request{};
    if (frameExecution_.usesSplitQueue()) {
        request.setCommandBuffer = [&](VkCommandBuffer next) {
            commandBuffer = next;
            sceneContext.commandBuffer = next;
            if (roomGlitchViews_) roomGlitchViews_->setScheduledCommandBuffer(next);
            applicationFrontend_->setViewCommandBuffer(next);
        };
    }
    request.scenePassCount = scenePassCount;
    request.recordingStart = recordingStart;
    if (sceneContext.gpuTimingEnabled) {
        request.timestamps.pool = timestampQueryPools_[gpu_.sync().slot()];
        request.timestamps.frameQueryCount = kTimestampQueryCount;
    }
    if (runOptions_.gpuPassTimingEnabled || (graphCapture_ && sceneContext.gpuTimingEnabled)) {
        request.timestamps.maximumTimedPasses = kMaximumTimedPasses;
        request.timestamps.passNames = &timestampPassNames_[gpu_.sync().slot()];
    }
    const auto previousLocal = graphCapture_ ? localReadReport_.recorded : 0;
    const auto metrics = frameExecution_.record(
        graph, commandRecorder, serialSceneRecorder, std::move(request));
    if (graphCapture_ || !runOptions_.renderGraphOutput.empty()) {
        const auto cpuMs = sceneContext.gpuTimingEnabled || !graphCapture_ ? metrics.recordingMilliseconds :
            std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - recordingStart).count();
        auto snapshot = graph.snapshot();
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
    if (runOptions_.gpuTimingEnabled) {
        submissionCounters_.graphPreparationMilliseconds += metrics.preparationMilliseconds;
        submissionCounters_.workerWaitMilliseconds += metrics.workerMilliseconds;
        submissionCounters_.graphExecutionMilliseconds += metrics.executionMilliseconds;
        ++submissionCounters_.frames;
        submissionCounters_.instances += frameCounters.instances;
        submissionCounters_.indirectDrawCalls += frameCounters.indirectDrawCalls;
        submissionCounters_.visibleInstances += frameCounters.visibleInstances;
        submissionCounters_.recordingMilliseconds += metrics.recordingMilliseconds;
        submissionCounters_.workerRecordedPasses += metrics.workerPasses;
        submissionCounters_.workerRecordedChunks += metrics.workerChunks;
        submissionCounters_.drawCalls += frameCounters.drawCalls;
        submissionCounters_.descriptorSetBinds += frameCounters.descriptorSetBinds;
        submissionCounters_.pipelineBinds += frameCounters.pipelineBinds;
        submissionCounters_.pushConstantUpdates += frameCounters.pushConstantUpdates;
    }
}
