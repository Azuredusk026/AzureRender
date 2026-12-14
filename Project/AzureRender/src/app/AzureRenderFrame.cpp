#include "assets/AssetDeformation.hpp"
#include "assets/image/ImageCodec.hpp"
#include "AzureRenderApp.hpp"
#include "AzureRenderInternal.hpp"
#include "app/ViewExecution.hpp"
#include "diagnostics/RuntimeDiagnostics.hpp"
#include "ecs/GameComponents.hpp"
#include "ecs/PostProcessVolume.hpp"
#include "render/CameraProjection.hpp"
#include "extensions/ISceneRenderer.hpp"
#include "platform/GlfwFrontend.hpp"
#include "render/RenderContext.hpp"
#include "render/RenderGraph.hpp"
#include "render/RenderFrameSnapshot.hpp"
#include "render/FrameTaskScheduler.hpp"
#include "runtime/AssetDatabase.hpp"
#include "scenes/BuiltinRendererCatalog.hpp"

#include <stb_easy_font.h>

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
#include <vector>

using namespace azurerender::internal;

void AzureRenderApp::drawFrame() {
    const auto frameStart = std::chrono::steady_clock::now();
    const double previousWait=submissionCounters_.frameSlotWaitMilliseconds+submissionCounters_.acquireMilliseconds
        +submissionCounters_.submitMilliseconds+submissionCounters_.presentMilliseconds;
    ++gameplayFrame_;
    if (runOptions_.gpuTimingEnabled) ++submissionCounters_.frameAttempts;
    vkCheck(
        vkWaitForFences(device_, 1, &inFlightFences_[currentFrame_], VK_TRUE, UINT64_MAX),
        "vkWaitForFences");
    graphicsCompleted_=std::max(graphicsCompleted_,graphicsFrameSubmissions_[currentFrame_]);
    if (viewGraphPool_) viewGraphPool_->retireFrame(graphicsCompleted_);
    applicationFrontend_->retireFrameViews();
    const auto fenceEnd = std::chrono::steady_clock::now();
    if (runOptions_.gpuTimingEnabled)
        submissionCounters_.frameSlotWaitMilliseconds += std::chrono::duration<double, std::milli>(fenceEnd - frameStart).count();
    applicationFrontend_->synchronizeRuntime();
    synchronizeGameUi();
    engineSettings_->applyPending();effectiveRenderSettings_=azurerender::resolveRenderSettings(*engineSettings_,renderSettings_);
    if(settingsRevision_!=engineSettings_->revision()) {
        settingsRevision_=engineSettings_->revision();
        if(engineSettings_->get("diagnostics.verbose").get<bool>())
            azurerender::RuntimeDiagnostics::instance().info("settings","Applied setting layers: "+engineSettings_->describe().dump());
    }
    applicationFrontend_->synchronizeViewportCamera();
    const unsigned samplingScale=effectiveRenderSettings_.antiAliasing==2?2:1;
    if((sceneRenderExtent_.width!=renderExtent_.width*samplingScale || sceneRenderExtent_.height!=renderExtent_.height*samplingScale
        ||(effectiveRenderSettings_.antiAliasing==3)!=temporalRequested_
        ||(effectiveRenderSettings_.antiAliasing==4)!=multisampleRequested_)
        &&!recreateSwapchain())return;
    collectGpuTiming(currentFrame_);
    workerCommandPools_->resetFrame(currentFrame_, inFlightFences_[currentFrame_]);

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
    const bool windowed = usesWindowSurface();
    std::uint32_t imageIndex = static_cast<std::uint32_t>(currentFrame_);
    if (windowed) {
        const auto acquireStart = std::chrono::steady_clock::now();
        const VkResult acquireResult = vkAcquireNextImageKHR(
            device_,
            swapchain_,
            UINT64_MAX,
            imageAvailableSemaphores_[currentFrame_],
            VK_NULL_HANDLE,
            &imageIndex);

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

    const bool captureSequenceFrame =
        fixedSimulation_
        && capturedFrames_ < runOptions_.captureFrameLimit;
    const bool captureThisFrame =
        screenshotRequested_ || captureSequenceFrame;
    screenshotRequested_ = false;
    azurerender::TransientResourceLease readback{};
    if (captureThisFrame) {
        if (!capturePool_) capturePool_ = std::make_unique<azurerender::TransientResourcePool>(gpuAllocator_);
        const VkDeviceSize screenshotSize =
            static_cast<VkDeviceSize>(swapchainExtent_.width)
            * swapchainExtent_.height
            * 4;
        if (readbackBufferSize_ != screenshotSize) {
            capturePool_->trim();
            readbackBufferSize_ = screenshotSize;
        }
        readback = capturePool_->acquireBuffer(
            screenshotSize, VK_BUFFER_USAGE_TRANSFER_DST_BIT, true, ++captureSerial_);
    }

    if (runOptions_.technicalSequence) {
        updateTechnicalSequenceState(capturedFrames_);
    }
    applicationFrontend_->drawPanels(imageIndex);
    applicationFrontend_->synchronizeRuntime();synchronizeGameUi();
    azurerender::SceneFrameData frameData;
    SceneFrameTimes sceneTimes{};
    const auto sceneStart = sampleTime();
    buildSceneFrameData(frameData, runOptions_.gpuTimingEnabled ? &sceneTimes : nullptr);
    const auto sceneEnd = sampleTime();
    // UI commands and Play/Stop may replace settings while building this frame.
    // Bind the LUT only after the final settings are available for recording.
    applicationFrontend_->applyViewportDiagnostic();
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
    uploadRing_.beginFrame(static_cast<std::uint32_t>(currentFrame_));
    updateHudBuffer(currentFrame_);
    updateGameUi(frameData.deltaSeconds);
    vkCheck(vkResetFences(device_, 1, &inFlightFences_[currentFrame_]), "vkResetFences");
    vkCheck(vkResetCommandBuffer(commandBuffers_[currentFrame_], 0), "vkResetCommandBuffer");
    const auto abandonRecording=[this]{
        if (viewGraphPool_) viewGraphPool_->abandonFrame(graphicsSubmission_ + 1);
        if(roomGlitchViews_)roomGlitchViews_->cancel(graphicsSubmission_+1);
        applicationFrontend_->cancelFrameViews();
        if(sceneRenderer_)sceneRenderer_->onFrameAbandoned();
        if(temporalReconstruction_)temporalReconstruction_->cancel();
    };
    const auto recordStart = sampleTime();
    try {
        recordCommandBuffer(
        commandBuffers_[currentFrame_],
        imageIndex,
        captureThisFrame
            ? readback.buffer.buffer
            : VK_NULL_HANDLE,
        frameSnapshot.frame());
    } catch(...) {
        abandonRecording();
        throw;
    }

    const auto recordEnd = sampleTime();
    const VkPipelineStageFlags waitStage = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    VkSubmitInfo submitInfo{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    submitInfo.commandBufferCount = 1;
    submitInfo.pCommandBuffers = &commandBuffers_[currentFrame_];
    if (windowed) {
        submitInfo.waitSemaphoreCount = 1;
        submitInfo.pWaitSemaphores = &imageAvailableSemaphores_[currentFrame_];
        submitInfo.pWaitDstStageMask = &waitStage;
        submitInfo.signalSemaphoreCount = 1;
        submitInfo.pSignalSemaphores = &renderFinishedSemaphores_[imageIndex];
    }
    const auto submitStart = std::chrono::steady_clock::now();
    auto& queues = graphQueues_[currentFrame_];
    const auto submitResult = queues && queues->pending()
        ? queues->submit(graphicsQueue_, computeQueue_, submitInfo, inFlightFences_[currentFrame_])
        : vkQueueSubmit(graphicsQueue_,1,&submitInfo,inFlightFences_[currentFrame_]);
    if(submitResult!=VK_SUCCESS)abandonRecording();
    vkCheck(submitResult,"vkQueueSubmit");
    graphicsFrameSubmissions_[currentFrame_]=++graphicsSubmission_;
    if(roomGlitchViews_)roomGlitchViews_->submitted(graphicsSubmission_);
    if(sceneRenderer_)sceneRenderer_->onFrameSubmitted(graphicsSubmission_);
    if(temporalReconstruction_)temporalReconstruction_->commit(graphicsSubmission_);
    applicationFrontend_->submitFrameViews();
    if (runOptions_.gpuTimingEnabled)
        submissionCounters_.submitMilliseconds += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - submitStart).count();
    if (runOptions_.gpuTimingEnabled) {
        timestampQuerySubmitted_[currentFrame_] = true;
    }

    if (captureThisFrame) {
        vkCheck(
            vkWaitForFences(
                device_,
                1,
                &inFlightFences_[currentFrame_],
                VK_TRUE,
                UINT64_MAX),
            "vkWaitForFences(screenshot)");
        try {
            std::string outputPath;
            if (captureSequenceFrame) {
                std::ostringstream filename;
                filename
                    << "frame_" << std::setfill('0') << std::setw(6)
                    << capturedFrames_ << ".png";
                outputPath =
                    (std::filesystem::u8path(runOptions_.captureDirectory)
                     / filename.str()).u8string();
            } else if (!pendingScreenshotLabel_.empty()) {
                const std::filesystem::path captureDirectory =
                    resourceLocator_.captureDirectory();
                std::filesystem::create_directories(captureDirectory);
                outputPath = (captureDirectory
                    / std::filesystem::u8path(pendingScreenshotLabel_ + ".png")).u8string();
            }
            saveScreenshot(
                readback.buffer.mapped,
                swapchainExtent_.width,
                swapchainExtent_.height,
                outputPath, captureSequenceFrame);
            ++validationScreenshots_;
            if (captureSequenceFrame) {
                ++capturedFrames_;
                if (capturedFrames_ == 1
                    || capturedFrames_ == runOptions_.captureFrameLimit
                    || capturedFrames_ % runOptions_.captureFps == 0) {
                    azurerender::RuntimeDiagnostics::instance().info(
                        "capture",
                        "Capture progress: " + std::to_string(capturedFrames_)
                            + " / "
                            + std::to_string(runOptions_.captureFrameLimit));
                }
            }
            capturePool_->retireFrame(readback.frame);
            pendingScreenshotLabel_.clear();
        } catch (...) {
            throw;
        }
    }

    if (windowed) {
        VkPresentInfoKHR presentInfo{VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};
        presentInfo.waitSemaphoreCount = 1;
        presentInfo.pWaitSemaphores = &renderFinishedSemaphores_[imageIndex];
        presentInfo.swapchainCount = 1;
        presentInfo.pSwapchains = &swapchain_;
        presentInfo.pImageIndices = &imageIndex;

        const auto presentStart = std::chrono::steady_clock::now();
        const VkResult presentResult = vkQueuePresentKHR(presentQueue_, &presentInfo);
        if (runOptions_.gpuTimingEnabled)
            submissionCounters_.presentMilliseconds += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - presentStart).count();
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
            const auto& allocation=gpuAllocator_.statistics();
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
    currentFrame_ = (currentFrame_ + 1) % kMaxFramesInFlight;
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
    if (!hudEnabled_ && !runOptions_.technicalSequence) {
        return;
    }

    struct EasyFontVertex {
        float x;
        float y;
        float z;
        std::array<std::uint8_t, 4> color;
    };
    static_assert(sizeof(EasyFontVertex) == 16);
    // Vertices are composed in scratch and uploaded as one ring slice so the
    // allocation carries the exact byte count of this frame's HUD.
    hudScratch_.resize(kMaxHudVertices);
    auto* destination = hudScratch_.data();
    std::uint32_t vertexCount = 0;
    const auto uploadHud = [&]() {
        hudVertexCounts_[frameIndex] = vertexCount;
        if (vertexCount == 0) {
            return;
        }
        const VkDeviceSize bytes = sizeof(HudVertex) * vertexCount;
        const auto slice = uploadRing_.allocate(bytes);
        std::memcpy(slice.mapped, hudScratch_.data(), bytes);
        hudVertexOffsets_[frameIndex] = slice.offset;
    };
    const float width = static_cast<float>(swapchainExtent_.width);
    const float height = static_cast<float>(swapchainExtent_.height);
    const auto toNdc = [width, height](const float x, const float y) {
        return std::array<float, 2>{
            x / width * 2.0F - 1.0F,
            y / height * 2.0F - 1.0F,
        };
    };
    const auto appendRectangle =
        [&](const float x0,
            const float y0,
            const float x1,
            const float y1,
            const std::array<std::uint8_t, 4>& color) {
            const std::array<std::array<float, 2>, 4> corners = {
                toNdc(x0, y0),
                toNdc(x1, y0),
                toNdc(x1, y1),
                toNdc(x0, y1),
            };
            constexpr std::array<std::uint32_t, 6> indices = {
                0, 1, 2, 0, 2, 3,
            };
            for (const std::uint32_t corner : indices) {
                if (vertexCount >= kMaxHudVertices) {
                    return;
                }
                destination[vertexCount++] = {
                    corners[corner],
                    color,
                };
            }
        };
    const auto appendText =
        [&](std::string value,
            const float x,
            const float y,
            const float scale,
            const std::array<std::uint8_t, 4>& color) {
            std::array<float, 32768> easyFontBuffer{};
            std::array<unsigned char, 4> easyColor = color;
            stb_easy_font_spacing(-0.25F);
            const int quadCount = stb_easy_font_print(
                0.0F,
                0.0F,
                value.data(),
                easyColor.data(),
                easyFontBuffer.data(),
                static_cast<int>(sizeof(easyFontBuffer)));
            const auto* source = reinterpret_cast<
                const EasyFontVertex*>(easyFontBuffer.data());
            constexpr std::array<std::uint32_t, 6> indices = {
                0, 1, 2, 0, 2, 3,
            };
            for (int quad = 0; quad < quadCount; ++quad) {
                for (const std::uint32_t corner : indices) {
                    if (vertexCount >= kMaxHudVertices) {
                        return;
                    }
                    const EasyFontVertex& sourceVertex =
                        source[quad * 4 + corner];
                    destination[vertexCount++] = {
                        toNdc(
                            x + sourceVertex.x * scale,
                            y + sourceVertex.y * scale),
                        sourceVertex.color,
                    };
                }
            }
        };

    std::uint64_t localChapterFrame = 0;
    std::uint64_t fadeFrames = 0;
    bool showHud = hudEnabled_;
    if (runOptions_.technicalSequence) {
        const std::uint64_t chapterFrames =
            runOptions_.captureFrameLimit / 5;
        localChapterFrame = capturedFrames_ % chapterFrames;
        fadeFrames = std::min<std::uint64_t>(
            chapterFrames / 3,
            std::max<std::uint64_t>(
                1,
                static_cast<std::uint64_t>(
                    runOptions_.captureFps * 35 / 100)));
        const std::uint64_t titleFrames =
            std::min<std::uint64_t>(
                chapterFrames,
                static_cast<std::uint64_t>(
                    runOptions_.captureFps * 2));
        float fadeOpacity = 0.0F;
        if (localChapterFrame < fadeFrames) {
            fadeOpacity =
                1.0F
                - static_cast<float>(localChapterFrame)
                    / static_cast<float>(fadeFrames);
        } else if (localChapterFrame
                   >= chapterFrames - fadeFrames) {
            fadeOpacity =
                static_cast<float>(
                    localChapterFrame
                    - (chapterFrames - fadeFrames)
                    + 1)
                / static_cast<float>(fadeFrames);
        }
        if (fadeOpacity > 0.0F) {
            appendRectangle(
                0.0F,
                0.0F,
                width,
                height,
                {
                    2,
                    5,
                    10,
                    static_cast<std::uint8_t>(
                        std::clamp(fadeOpacity, 0.0F, 1.0F)
                        * 255.0F),
                });
        }

        if (localChapterFrame < titleFrames) {
            constexpr std::array<const char*, 5> kTitles = {
                "BEAUTY RENDER",
                "WORLD NORMAL",
                "INTERNAL OUTLINE",
                "SHADOW MAP",
                "BEAUTY + GPU HUD",
            };
            constexpr std::array<const char*, 5> kSubtitles = {
                "STYLIZED FORWARD OUTPUT",
                "GEOMETRIC NORMAL ATTACHMENT",
                "DEPTH + NORMAL EDGE RESPONSE",
                "2048 X 2048 LIGHT SPACE DEPTH",
                "LIVE VULKAN PASS TIMING",
            };
            const std::size_t chapter = std::min<std::size_t>(
                technicalSequenceChapter_,
                kTitles.size() - 1);
            const std::uint64_t titleFadeFrames =
                std::max<std::uint64_t>(
                    1,
                    std::min<std::uint64_t>(
                        runOptions_.captureFps / 4,
                        titleFrames / 4));
            float titleOpacity = 1.0F;
            if (localChapterFrame < titleFadeFrames) {
                titleOpacity =
                    static_cast<float>(localChapterFrame)
                    / static_cast<float>(titleFadeFrames);
            } else if (localChapterFrame
                       >= titleFrames - titleFadeFrames) {
                titleOpacity =
                    static_cast<float>(
                        titleFrames - localChapterFrame)
                    / static_cast<float>(titleFadeFrames);
            }
            const float titleScale =
                std::clamp(height / 720.0F, 1.0F, 1.5F) * 1.65F;
            const float subtitleScale = titleScale * 0.58F;
            std::string title = kTitles[chapter];
            std::string subtitle = kSubtitles[chapter];
            const float titleWidth =
                static_cast<float>(stb_easy_font_width(title.data()))
                * titleScale;
            const float subtitleWidth =
                static_cast<float>(stb_easy_font_width(subtitle.data()))
                * subtitleScale;
            const std::uint8_t alpha = static_cast<std::uint8_t>(
                std::clamp(titleOpacity, 0.0F, 1.0F) * 255.0F);
            const float titleY = height * 0.43F;
            appendText(
                title,
                (width - titleWidth) * 0.5F,
                titleY,
                titleScale,
                {226, 246, 250, alpha});
            appendText(
                subtitle,
                (width - subtitleWidth) * 0.5F,
                titleY + 28.0F * titleScale,
                subtitleScale,
                {83, 216, 238, alpha});
        }
        showHud = hudEnabled_
            && localChapterFrame >= fadeFrames;
    }
    if (!showHud) {
        uploadHud();
        return;
    }


    constexpr std::array<const char*, 5> kDiagnosticNames = {
        "BEAUTY",
        "WORLD NORMAL",
        "INTERNAL OUTLINE",
        "SHADOW MAP",
        "DEPTH",
    };

    std::ostringstream text;
    text << "AZURERENDER VULKAN RENDERER\n"
         << "GPU  : " << printableHudText(selectedGpuName_, 46) << '\n'
         << "FRAME: " << swapchainExtent_.width << 'X'
         << swapchainExtent_.height
         << "  VIEW: " << kDiagnosticNames[effectiveRenderSettings_.diagnosticView]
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
    std::string textValue = text.str();

    const int textWidth = stb_easy_font_width(textValue.data());
    const int textHeight = stb_easy_font_height(textValue.data());

    const float scale = std::clamp(height / 720.0F, 1.0F, 1.5F);
    const float panelX = 18.0F;
    const float panelY = 18.0F;
    const float textX = panelX + 18.0F;
    const float textY = panelY + 16.0F;
    const float panelWidth =
        std::min(
            static_cast<float>(textWidth) * scale + 36.0F,
            width - panelX * 2.0F);
    const float panelHeight =
        static_cast<float>(textHeight) * scale + 32.0F;
    appendRectangle(
        panelX,
        panelY,
        panelX + panelWidth,
        panelY + panelHeight,
        {7, 15, 27, 224});
    appendRectangle(
        panelX,
        panelY,
        panelX + 5.0F,
        panelY + panelHeight,
        {54, 207, 232, 255});
    appendText(
        textValue,
        textX,
        textY,
        scale,
        {218, 241, 248, 255});
    uploadHud();
}



void AzureRenderApp::recordCommandBuffer(
    VkCommandBuffer commandBuffer,
    const std::uint32_t imageIndex,
    const VkBuffer screenshotBuffer,
    [[maybe_unused]] const azurerender::SceneFrameData& frame) {
    const auto recordingStart = std::chrono::steady_clock::now();
    GroundGridUniform grid{};
    applicationFrontend_->configureGrid(grid);
    auto& gridBuffer=groundGridUniforms_.at(imageIndex);
    std::memcpy(gridBuffer.mapped,&grid,sizeof(grid));gpuAllocator_.flush(gridBuffer,0,sizeof(grid));
    azurerender::RenderContext sceneContext;
    buildRenderContext(sceneContext,frame.renderSettings,frame.sceneSnapshot.get(),false);
    sceneContext.currentFrame = static_cast<std::uint32_t>(currentFrame_);
    sceneContext.imageIndex = imageIndex;
    sceneContext.commandBuffer = commandBuffer;
    azurerender::rhi::VulkanCommandRecorder commandRecorder(commandBuffer, false, rhi_->dynamicRenderingCommands());
    sceneContext.commands = &commandRecorder;
    sceneContext.sceneFramebuffer = sceneMultisampling_?sceneMultisampling_->framebuffer(sceneContext.currentFrame):swapchainFramebuffers_[imageIndex];
    if(!sceneMultisampling_){
        sceneContext.sceneDepthImage=depthImages_[imageIndex].image;sceneContext.sceneDepthView=depthImageViews_[imageIndex];
        sceneContext.sceneColorImages={sceneColorImages_[imageIndex].image,normalImages_[imageIndex].image,displayMaskImages_[imageIndex].image};
    }
    if (runOptions_.gpuTimingEnabled && !timestampQueryPools_.empty()) {
        sceneContext.timestampQueryPool =
            timestampQueryPools_[currentFrame_];
    }
    sceneContext.timestampQueryCount = kTimestampQueryCount;
    sceneContext.gpuTimingEnabled = runOptions_.gpuTimingEnabled;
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
            VK_IMAGE_ASPECT_DEPTH_BIT | (materialStencil_ ? VK_IMAGE_ASPECT_STENCIL_BIT : 0),
            depthImageViews_[imageIndex]),
        importAttachment("scene-normal", normalImages_[imageIndex].image, VK_IMAGE_ASPECT_COLOR_BIT, normalImageViews_[imageIndex]),
        importAttachment("shadow-map", shadowImage_.image, VK_IMAGE_ASPECT_DEPTH_BIT)};
    resources.displayMask=importAttachment("display-mask",displayMaskImages_[imageIndex].image,VK_IMAGE_ASPECT_COLOR_BIT);
    azurerender::rhi::ImageBarrierDesc outputState{};
    outputState.image = swapchainImages_[imageIndex];
    // Match the attachment's final layout before a capture transitions the output.
    outputState.newLayout = presentationOutputLayout();
    outputState.dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    outputState.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    const auto output = graph.importImage("output", outputState);
    azurerender::rhi::VulkanCommandRecorder serialSceneRecorder(commandBuffer, true, rhi_->dynamicRenderingCommands());
    if (runOptions_.parallelRecordingDisabled) sceneContext.commands = &serialSceneRecorder;
    bool temporalReady=false;std::array<azurerender::RenderGraph::ResourceId,2> temporalMotion{};
    if(temporalReconstruction_&&sceneRenderer_&&sceneRenderer_->capabilities().supportsMotionVectors){
        temporalMotion=temporalReconstruction_->importMotion(graph,"main");resources.motion=temporalMotion[0];resources.motionSurfaceDepth=temporalMotion[1];
        const auto* rendererState=sceneRenderer_->sceneState();
        if(rendererState&&rendererState->temporalFrame){temporalReconstruction_->prepare(*rendererState->temporalFrame,sceneContext.currentFrame,imageIndex);temporalReady=true;}
        else temporalReconstruction_->cancel();
    }
    auto sceneResources=resources;
    const azurerender::game::ScreenBlackout* blackout = nullptr;
    const azurerender::game::ScreenChromatic* chromatic = nullptr;
    const azurerender::game::ScreenMove* screenMove = nullptr;
    const azurerender::game::ScreenGlitch* glitch = nullptr;
    std::optional<azurerender::RenderGraph::ResourceId> opaqueColor;
    if (effectiveRenderSettings_.diagnosticView == 0) {
        if (const auto* runtime = activeRuntime()) {
            if (const auto* effects = runtime->world().findComponentArray<azurerender::game::ScreenBlackout>()) {
                for (const auto& effect : effects->dense())
                    if (effect.ratio > 0 && (!blackout || effect.ratio > blackout->ratio)) blackout = &effect;
            }
            if (const auto* effects = runtime->world().findComponentArray<azurerender::game::ScreenChromatic>()) {
                for (const auto& effect : effects->dense())
                    if (effect.ratio > 0 && (!chromatic || effect.ratio > chromatic->ratio)) chromatic = &effect;
            }
            if (const auto* effects = runtime->world().findComponentArray<azurerender::game::ScreenMove>()) {
                for (const auto& effect : effects->dense())
                    if (effect.ratio > 0 && (!screenMove || effect.ratio > screenMove->ratio)) screenMove = &effect;
            }
            if (const auto* effects = runtime->world().findComponentArray<azurerender::game::ScreenGlitch>()) {
                for (const auto& effect : effects->dense())
                    if ((effect.ratio > 0 || effect.cameraActive) && (!glitch || effect.ratio > glitch->ratio))
                        glitch = &effect;
            }
        }
    }
    std::array<azurerender::RenderGraph::ResourceId,3> multisampleSources{};
    if(sceneMultisampling_){multisampleSources=sceneMultisampling_->importSources(graph,sceneContext.currentFrame,"main-samples");
        sceneResources.color=multisampleSources[0];sceneResources.depth=multisampleSources[1];sceneResources.normal=multisampleSources[2];
        sceneResources.displayMask=sceneMultisampling_->importDisplayMaskSource(graph,sceneContext.currentFrame,"main-samples");}
    if (sceneRenderer_ != nullptr) sceneRenderer_->registerPasses(graph, sceneResources, sceneContext);
    if (blackout) {
        const auto& registered = graph.resources();
        const auto found = std::find_if(registered.begin(), registered.end(), [](const auto& resource) {
            return resource.name == azurerender::kCameraOpaqueColorResource && resource.initial.image;
        });
        if (found != registered.end())
            opaqueColor = static_cast<azurerender::RenderGraph::ResourceId>(found - registered.begin());
    }
    if (opaqueColor) {
        auto* assets = activeAssets();
        if (!assets) throw std::logic_error("Blackout requires the active room asset database");
        const auto ramp = assets->resolveReference(blackout->ramp);
        const auto timeline = assets->resolveReference(blackout->timeline);
        if (!screenBlackout_ || !screenBlackout_->matches(ramp, timeline)) {
            VkPhysicalDeviceProperties properties{};
            vkGetPhysicalDeviceProperties(physicalDevice_, &properties);
            auto candidate = std::make_unique<azurerender::ScreenBlackoutGpu>(*rhi_, postProcessRenderPass_,
                static_cast<std::uint32_t>(kMaxFramesInFlight), resourceLocator_.shaderDirectory(), ramp, timeline,
                properties.vendorID == 0x10DE);
            if (screenBlackout_) vkCheck(vkDeviceWaitIdle(device_), "vkDeviceWaitIdle(replace screen blackout)");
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
    if (glitch && glitch->cameraActive) {
        if (!sceneRenderer_ || !frame.sceneSnapshot)
            throw std::logic_error("Screen glitch requires an active scene view");
        auto camera = frame.camera.view;
        camera.referenceCalibration.reset();
        camera.projection = azurerender::CameraProjectionKind::Perspective;
        camera.projectionOffsetX = camera.projectionOffsetY = 0.F;
        camera.fov = glitch->fieldOfView * .017453292519943295F;
        camera.nearPlane = glitch->nearPlane;
        camera.farPlane = glitch->farPlane;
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
        roomGlitchViews_->complete(graphicsCompleted_);
        roomGlitchViews_->schedule(graph, frame, sceneContext, graphicsSubmission_ + 1);
        if (glitch && glitch->ratio > 0)
            glitchInput = roomGlitchViews_->sampleForGraph(roomGlitchView_, graph, graphicsSubmission_ + 1);
    }
    if (glitchInput) {
        auto* assets = activeAssets();
        if (!assets) throw std::logic_error("Screen glitch requires the active room asset database");
        const auto timeline = assets->resolveReference(glitch->timeline);
        const std::initializer_list<azurerender::ScreenEffectTexture> textures{{timeline, {64, 1}, VK_FILTER_LINEAR}};
        if (!screenGlitch_ || !screenGlitch_->matches(textures)) {
            auto effect = std::make_unique<azurerender::ScreenEffectGpu>(*rhi_, postProcessRenderPass_,
                swapchainFormat_, renderExtent_, static_cast<std::uint32_t>(kMaxFramesInFlight), screenAttachmentSampler_,
                resourceLocator_.shaderDirectory() / "opening_glitch.frag.spv", textures, true);
            if (screenGlitch_) vkCheck(vkDeviceWaitIdle(device_), "vkDeviceWaitIdle(replace screen glitch)");
            screenGlitch_ = std::move(effect);
        }
        screenGlitch_->bindInput(sceneContext.currentFrame, glitchInput->view);
    }
    const auto scenePassCount = graph.passes().size();
    const bool showcaseDisplay=runOptions_.qaShowcasePresentation;
    const bool encodeSrgb=swapchainFormat_!=VK_FORMAT_B8G8R8A8_SRGB && swapchainFormat_!=VK_FORMAT_R8G8B8A8_SRGB;
    const auto drawGrade=[&] {
        vkCmdBindPipeline(
            commandBuffer,
            VK_PIPELINE_BIND_POINT_GRAPHICS,
            innerOutlinePipeline_);
        vkCmdBindDescriptorSets(
            commandBuffer,
            VK_PIPELINE_BIND_POINT_GRAPHICS,
            postProcessPipelineLayout_,
            0,
            1,
            &postProcessDescriptorSets_[imageIndex],
            0,
            nullptr);
        const PostProcessPushConstants postProcessConstants{
            effectiveRenderSettings_.diagnosticView == 2
                ? 1.0F
                : (effectiveRenderSettings_.innerOutlineEnabled
                    ? effectiveRenderSettings_.outline.strength : 0.0F),
            effectiveRenderSettings_.outline.depthThreshold,
            effectiveRenderSettings_.outline.normalThreshold,
            static_cast<float>(effectiveRenderSettings_.diagnosticView),
            effectiveRenderSettings_.grade.exposureEv,
            (effectiveRenderSettings_.grade.toneMappingEnabled ? 1U : 0U) |
                (qaEffectName_ == "bloom" && qaEffectStateName_ == "isolation" ? 2U : 0U),
            effectiveRenderSettings_.bloom.enabled
                && !(qaEffectName_ == "bloom" && !qaEffectEnabled_)
                ? effectiveRenderSettings_.bloom.strength : 0.0F,
            azurerender::ecs::packHalf2x16(effectiveRenderSettings_.grade.sourceJitterPixels[0],
                                          effectiveRenderSettings_.grade.sourceJitterPixels[1]),
            {
                effectiveRenderSettings_.outline.color[0],
                effectiveRenderSettings_.outline.color[1],
                effectiveRenderSettings_.outline.color[2],
                effectiveRenderSettings_.grade.vignetteStrength,
            },
            {
                effectiveRenderSettings_.grade.saturation,
                effectiveRenderSettings_.grade.contrast,
                effectiveRenderSettings_.bloom.threshold,
                showcaseDisplay ? 0.0F : displayMaskSelector,
            },
            {
                effectiveRenderSettings_.grade.tint[0],
                effectiveRenderSettings_.grade.tint[1],
                effectiveRenderSettings_.grade.tint[2],
                effectiveRenderSettings_.grade.vignetteInner,
            },
            {static_cast<float>(effectiveRenderSettings_.antiAliasing),effectiveRenderSettings_.cameraNear,
             effectiveRenderSettings_.cameraFar},
            azurerender::ecs::packHalf2x16(effectiveRenderSettings_.grade.lensDispersion[0],
                                           effectiveRenderSettings_.grade.lensDispersion[1]),
            {effectiveRenderSettings_.grade.lut.asset.empty()?0.0F:static_cast<float>(colorGradingLut_->dimension()),
             effectiveRenderSettings_.grade.lut.exposureMultiplier,static_cast<float>(colorGradingLut_->inputDomain()),
             encodeSrgb ? 1.0F : 0.0F},
            {
                azurerender::ecs::packHalf2x16(effectiveRenderSettings_.grade.lift[0], effectiveRenderSettings_.grade.gamma[0]),
                azurerender::ecs::packHalf2x16(effectiveRenderSettings_.grade.lift[1], effectiveRenderSettings_.grade.gamma[1]),
                azurerender::ecs::packHalf2x16(effectiveRenderSettings_.grade.lift[2], effectiveRenderSettings_.grade.gamma[2]),
                azurerender::ecs::floatBitsToUint(effectiveRenderSettings_.grade.vignetteOuter),
            },
        };
        vkCmdPushConstants(
            commandBuffer,
            postProcessPipelineLayout_,
            VK_SHADER_STAGE_FRAGMENT_BIT,
            0,
            sizeof(postProcessConstants),
            &postProcessConstants);
        vkCmdDraw(commandBuffer, 3, 1, 0, 0);
    };
    const auto gradeInputs=[&](auto pass) {
        graph.use(pass,resources.color,azurerender::RenderGraphUsage::Sampled,false);
        graph.use(pass,resources.depth,azurerender::RenderGraphUsage::Sampled,false);
        graph.use(pass,resources.normal,azurerender::RenderGraphUsage::Sampled,false);
        graph.use(pass,displayMaskForGrade,azurerender::RenderGraphUsage::Sampled,false);
        graph.use(pass,resources.shadow,azurerender::RenderGraphUsage::Sampled,false);
    };
    auto* spatial=showcaseDisplay ? nullptr : spatialAntiAliasing_.at(imageIndex).get();
    float noiseOpacity = 0;
    bool samplesNoiseTimeline = false;
    const auto unstableOpacity = [&](const azurerender::game::ScreenNoise& noise) {
        if (noise.opacity <= 0.F || noise.unstable <= 0.F || noise.instabilityTimeline.empty())
            return noise.opacity;
        auto* assets = activeAssets();
        if (!assets) throw std::logic_error("Screen noise requires the active scene asset database");
        const auto path = assets->resolveReference(noise.instabilityTimeline);
        auto found = screenNoiseTimelines_.find(path);
        if (found == screenNoiseTimelines_.end()) {
            std::array<float, 64> curve{};
            const auto image = azurerender::decodeImageFile(path);
            if (image.width != curve.size() || image.height != 1)
                throw std::invalid_argument("Screen noise requires a 64-by-1 instability timeline");
            const auto rgba = azurerender::imageLinearRgba(image);
            for (std::size_t i = 0; i < curve.size(); ++i)
                curve[i] = std::clamp(rgba[i * 4], 0.F, 1.F);
            found = screenNoiseTimelines_.emplace(path, curve).first;
        }
        samplesNoiseTimeline = true;
        const auto& curve = found->second;
        // Linear repeat sampling follows texel centers for the time modulation curve.
        const auto cycle = static_cast<float>(frame.timeSeconds) * .1F;
        const auto length = static_cast<int>(curve.size());
        const auto coordinate = (cycle - std::floor(cycle)) * float(length) - .5F;
        const auto left = static_cast<int>(std::floor(coordinate));
        const auto weight = coordinate - float(left);
        const auto a = curve[(left + length) % length];
        const auto b = curve[(left + length + 1) % length];
        return noise.opacity * (1.F - std::min(noise.unstable, 1.F) * (a + weight * (b - a)));
    };
    if (effectiveRenderSettings_.diagnosticView == 0) {
        if (const auto* runtime = activeRuntime()) {
            const auto* noise = runtime->world().findComponentArray<azurerender::game::ScreenNoise>();
            if (noise) {
                for (const auto& value : noise->dense())
                    noiseOpacity = std::max(noiseOpacity, unstableOpacity(value));
            }
        }
    }
    if (!samplesNoiseTimeline) screenNoiseTimelines_.clear();
    std::optional<std::uint32_t> linearDisplay;
    if (spatial) {
        linearDisplay=importAttachment("linear-display",spatial->inputImage().image,VK_IMAGE_ASPECT_COLOR_BIT);
        const auto gradePass=graph.addPass("post-process-grade", [&] {
            VkRenderPassBeginInfo pass{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
            pass.renderPass=spatial->inputPass();
            pass.framebuffer=spatial->inputFramebuffer();
            pass.renderArea.extent=sceneRenderExtent_;
            vkCmdBeginRenderPass(commandBuffer,&pass,VK_SUBPASS_CONTENTS_INLINE);
            VkViewport viewport{0,0,float(sceneRenderExtent_.width),float(sceneRenderExtent_.height),0,1};
            VkRect2D scissor{{0,0},sceneRenderExtent_};
            vkCmdSetViewport(commandBuffer,0,1,&viewport);
            vkCmdSetScissor(commandBuffer,0,1,&scissor);
            drawGrade();
            vkCmdEndRenderPass(commandBuffer);
        });
        gradeInputs(gradePass);
        graph.attachment(gradePass,*linearDisplay,azurerender::RenderGraphUsage::ColorAttachment,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    }
    const auto beginDisplayPass = [&] {
        VkRenderPassBeginInfo finalPass{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
        finalPass.renderPass = postProcessRenderPass_;
        finalPass.framebuffer = postProcessFramebuffers_[imageIndex];
        finalPass.renderArea.extent = renderExtent_;
        vkCmdBeginRenderPass(commandBuffer, &finalPass, VK_SUBPASS_CONTENTS_INLINE);
        commandRecorder.setViewport(static_cast<float>(renderExtent_.width), static_cast<float>(renderExtent_.height));
        commandRecorder.setScissor(renderExtent_);
    };
    const auto drawDisplay = [&] {
        if (spatial) {
            spatial->resolve(commandRecorder, azurerender::spatialAntiAliasingMode(
                effectiveRenderSettings_.antiAliasing, temporalReady, sceneMultisampling_ != nullptr),
                encodeSrgb, effectiveRenderSettings_.diagnosticView != 0);
        } else {
            drawGrade();
        }
    };
    const auto displayInputs = [&](auto pass) {
        if (linearDisplay) graph.use(pass, *linearDisplay, azurerender::RenderGraphUsage::Sampled, false);
        else gradeInputs(pass);
    };
    auto displayTarget = output;
    const auto displayLayout = editorUiEnabled_ ? VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL : presentationOutputLayout();
    const auto* holdRuntime = activeRuntime();
    bool holdRequested = false;
    if (holdRuntime && effectiveRenderSettings_.diagnosticView == 0) {
        if (const auto* holds = holdRuntime->world().findComponentArray<azurerender::game::ScreenFrameHold>()) {
            for (const auto& hold : holds->dense()) holdRequested = holdRequested || hold.active;
        }
    }
    const azurerender::FrameHoldView holdView{
        holdRuntime ? holdRuntime->sceneRevision() : 0, renderExtent_.width, renderExtent_.height,
        reinterpret_cast<std::uintptr_t>(holdRuntime)};
    const auto holdAction = screenFrameHold_.plan(holdRequested, holdView);
    const bool captureHold = holdAction == azurerender::FrameHoldAction::Capture;
    const bool replayHold = holdAction == azurerender::FrameHoldAction::Replay;
    std::optional<azurerender::RenderGraph::ResourceId> heldColor;
    if (captureHold || replayHold) {
        if (!heldScreen_) {
            heldScreen_ = std::make_unique<azurerender::ScreenEffectGpu>(*rhi_, postProcessRenderPass_,
                swapchainFormat_, renderExtent_, 1, screenAttachmentSampler_,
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
        heldScreenSubmission_ = graphicsSubmission_ + 1;
    } else if (heldScreen_ && heldScreenSubmission_ <= graphicsCompleted_) {
        heldScreen_.reset();
        heldScreenReady_ = false;
    }
    const auto displayImage = editorUiEnabled_ ? editorViewportImages_[imageIndex].image : swapchainImages_[imageIndex];
    if (editorUiEnabled_ && (chromatic || screenMove || heldColor))
        displayTarget = importAttachment("viewport-display-color", displayImage, VK_IMAGE_ASPECT_COLOR_BIT);
    std::optional<azurerender::RenderGraph::ResourceId> chromaticInput;
    std::optional<azurerender::RenderGraph::ResourceId> movementInput;
    const float seconds = static_cast<float>(frame.timeSeconds);
    const float width = static_cast<float>(renderExtent_.width);
    const float height = static_cast<float>(renderExtent_.height);
    const auto drawChromatic = [&] {
        screenChromatic_->record(commandRecorder, sceneContext.currentFrame, {seconds, chromatic->ratio,
            chromatic->unstable, chromatic->filamentScale, chromatic->rage, width, height, encodeSrgb ? 1.F : 0.F});
    };
    if (chromatic || screenMove) {
        auto* assets = activeAssets();
        if (!assets) throw std::logic_error("Opening effects require the active room asset database");
        const auto source = displayImage;
        const auto prepareColor = graph.addPass("post-process-display-color", [&] {
            beginDisplayPass();
            drawDisplay();
            vkCmdEndRenderPass(commandBuffer);
        });
        displayInputs(prepareColor);
        graph.attachment(prepareColor, displayTarget, azurerender::RenderGraphUsage::ColorAttachment, displayLayout);

        const auto captureInput = [&](auto& gpu, const char* shader,
                                      std::initializer_list<azurerender::ScreenEffectTexture> textures,
                                      const char* imageName, const char* copyName, const char* targetName) {
            if (!gpu || !gpu->matches(textures)) {
                auto candidate = std::make_unique<azurerender::ScreenEffectGpu>(*rhi_, postProcessRenderPass_,
                    swapchainFormat_, renderExtent_, static_cast<std::uint32_t>(kMaxFramesInFlight),
                    screenAttachmentSampler_, resourceLocator_.shaderDirectory() / shader, textures);
                if (gpu) vkCheck(vkDeviceWaitIdle(device_), "vkDeviceWaitIdle(replace screen effect)");
                gpu = std::move(candidate);
            }
            const auto destination = gpu->inputImage(sceneContext.currentFrame);
            const auto input = importAttachment(imageName, destination, VK_IMAGE_ASPECT_COLOR_BIT);
            const auto copyColor = graph.addPass(copyName, [&, source, destination] {
                VkImageCopy copy{};
                copy.srcSubresource = copy.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
                copy.extent = {renderExtent_.width, renderExtent_.height, 1};
                vkCmdCopyImage(commandBuffer, source, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                    destination, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copy);
            });
            graph.use(copyColor, displayTarget, azurerender::RenderGraphUsage::TransferSrc, false);
            graph.use(copyColor, input, azurerender::RenderGraphUsage::TransferDst, true);
            const auto reuseTarget = graph.addPass(targetName);
            graph.use(reuseTarget, displayTarget, azurerender::RenderGraphUsage::ColorAttachment, true);
            return input;
        };
        if (chromatic) {
            const std::initializer_list<azurerender::ScreenEffectTexture> textures{
                {assets->resolveReference(chromatic->noise), {256, 256}, VK_FILTER_LINEAR},
                {assets->resolveReference(chromatic->timeline), {64, 1}, VK_FILTER_LINEAR}};
            chromaticInput = captureInput(screenChromatic_, "opening_chromatic.frag.spv", textures,
                "chromatic-screen-source", "post-process-chromatic-source", "post-process-chromatic-target");
        }
        if (screenMove) {
            if (chromaticInput) {
                const auto tint = graph.addPass("post-process-chromatic", [&] {
                    beginDisplayPass();
                    drawChromatic();
                    vkCmdEndRenderPass(commandBuffer);
                });
                graph.use(tint, *chromaticInput, azurerender::RenderGraphUsage::Sampled, false);
                graph.attachment(tint, displayTarget, azurerender::RenderGraphUsage::ColorAttachment, displayLayout);
            }
            if (!screenMove_) {
                VkPhysicalDeviceProperties properties{};
                vkGetPhysicalDeviceProperties(physicalDevice_, &properties);
                screenMovePrecedingBand_ = properties.vendorID == 0x10DE;
            }
            const std::initializer_list<azurerender::ScreenEffectTexture> textures{
                {assets->resolveReference(screenMove->bands), {1, 32}, VK_FILTER_NEAREST, VK_FORMAT_R8G8B8A8_UNORM},
                {assets->resolveReference(screenMove->instability), {64, 1}, VK_FILTER_LINEAR},
                {assets->resolveReference(screenMove->flow), {32, 18}, VK_FILTER_NEAREST, VK_FORMAT_R8G8B8A8_SRGB, true},
                {assets->resolveReference(screenMove->timeline), {32, 1}, VK_FILTER_NEAREST}};
            movementInput = captureInput(screenMove_, "opening_screen_move.frag.spv", textures,
                "movement-screen-source", "post-process-movement-source", "post-process-movement-target");
        }
    }
    const auto composite=graph.addPass("post-process-hud",[&]{
    beginDisplayPass();
    if (replayHold) {
        heldScreen_->record(commandRecorder, 0, {});
        vkCmdEndRenderPass(commandBuffer);
        return;
    }
    if (movementInput) {
        screenMove_->record(commandRecorder, sceneContext.currentFrame, {seconds, screenMove->ratio,
            screenMove->speed, screenMove->unstable, width, height, screenMovePrecedingBand_ ? 1.F : 0.F});
    } else if (chromaticInput) {
        drawChromatic();
    } else {
        drawDisplay();
    }
    if (glitchInput) {
        std::array<float,12> values{seconds,glitch->ratio,glitch->length,glitch->dotScale,glitch->speed,glitch->unstable};
        if (glitchVendorId_ == 0x8086) {
            const float step = std::floor(seconds * glitch->speed);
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
            blackout->ratio, blackout->blind, blackout->unstable, blackout->length, blackout->dotScale,
            blackout->speed, blackout->blindTop, blackout->blindBottom,
        };
        screenBlackout_->record(commandRecorder, sceneContext.currentFrame, renderExtent_,
            static_cast<float>(frame.timeSeconds), values);
    }
    if (noiseOpacity > 0) {
        const std::array<float, 4> noise{
            noiseOpacity, static_cast<float>(frame.timeSeconds),
            static_cast<float>(renderExtent_.width), static_cast<float>(renderExtent_.height)};
        vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, screenNoisePipeline_);
        vkCmdPushConstants(commandBuffer, postProcessPipelineLayout_, VK_SHADER_STAGE_FRAGMENT_BIT,
            0, sizeof(noise), noise.data());
        vkCmdDraw(commandBuffer, 3, 1, 0, 0);
    }
    if (!captureHold && (hudEnabled_ || runOptions_.technicalSequence) &&
        hudVertexCounts_[currentFrame_] > 0) {
        vkCmdBindPipeline(
            commandBuffer,
            VK_PIPELINE_BIND_POINT_GRAPHICS,
            hudPipeline_);
        const VkBuffer hudBuffer = uploadRing_.buffer();
        vkCmdBindVertexBuffers(
            commandBuffer,
            0,
            1,
            &hudBuffer,
            &hudVertexOffsets_[currentFrame_]);
        vkCmdDraw(
            commandBuffer,
            hudVertexCounts_[currentFrame_],
            1,
            0,
            0);
    }
    if(!captureHold && gameUiRenderer_ && gameUi_){const auto before=gameUiRenderer_->drawCalls();gameUiRenderer_->record(commandRecorder);uiDrawCalls_+=gameUiRenderer_->drawCalls()-before;}
    vkCmdEndRenderPass(commandBuffer);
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
        const auto copy = graph.addPass("hold-scene-color", [&] {
            VkImageCopy region{};
            region.srcSubresource = region.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
            region.extent = {renderExtent_.width, renderExtent_.height, 1};
            vkCmdCopyImage(commandBuffer, displayImage, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                heldScreen_->inputImage(0), VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
        });
        graph.use(copy, displayTarget, azurerender::RenderGraphUsage::TransferSrc, false);
        graph.use(copy, *heldColor, azurerender::RenderGraphUsage::TransferDst, true);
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
    if (runOptions_.gpuTimingEnabled) {
        vkCmdWriteTimestamp(
            commandBuffer,
            VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,
            timestampQueryPools_[currentFrame_],
            3);
    }

    if (screenshotBuffer != VK_NULL_HANDLE) {
        commandRecorder.copyImageToBuffer(swapchainImages_[imageIndex], screenshotBuffer, swapchainExtent_);
    }
    });
    if (screenshotBuffer != VK_NULL_HANDLE) {
        graph.use(capture, output, azurerender::RenderGraphUsage::TransferSrc, false);
    } else {
        graph.read(capture, output);
    }
    if (usesWindowSurface() && (screenshotBuffer != VK_NULL_HANDLE || captureHold)) {
        const auto present = graph.addPass("present");
        graph.use(present, output, azurerender::RenderGraphUsage::Present, false);
        graph.dependsOn(present, capture);
    }
    if (!viewGraphPool_) viewGraphPool_ = std::make_unique<azurerender::TransientResourcePool>(gpuAllocator_);
    azurerender::ViewRecordingRequest request{};
    request.transientResources = viewGraphPool_.get();
    request.submission = graphicsSubmission_ + 1;
    request.commandBuffer = commandBuffer;
    if (computeQueue_ && computeQueueFamily_ != graphicsQueueFamily_) {
        auto& queues = graphQueues_[currentFrame_];
        if (!queues) queues = std::make_unique<azurerender::rhi::GraphQueueSubmission>(device_, graphicsQueueFamily_, computeQueueFamily_);
        request.queues = queues.get();
        request.graphicsFamily = graphicsQueueFamily_;
        request.computeFamily = computeQueueFamily_;
        request.setCommandBuffer = [&](VkCommandBuffer next) {
            commandBuffer = next;
            sceneContext.commandBuffer = next;
            if (roomGlitchViews_) roomGlitchViews_->setScheduledCommandBuffer(next);
            applicationFrontend_->setViewCommandBuffer(next);
        };
    }
    request.frameIndex = currentFrame_;
    request.scenePassCount = scenePassCount;
    request.parallelRecordingDisabled = runOptions_.parallelRecordingDisabled;
    request.recordingStart = recordingStart;
    if (runOptions_.gpuTimingEnabled) {
        request.timestamps.pool = timestampQueryPools_[currentFrame_];
        request.timestamps.frameQueryCount = kTimestampQueryCount;
    }
    if (runOptions_.gpuPassTimingEnabled) {
        request.timestamps.maximumTimedPasses = kMaximumTimedPasses;
        request.timestamps.passNames = &timestampPassNames_[currentFrame_];
    }
    const auto metrics = azurerender::recordView(
        graph, commandRecorder, serialSceneRecorder, *workerCommandPools_, recordingWorkers_, request);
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
