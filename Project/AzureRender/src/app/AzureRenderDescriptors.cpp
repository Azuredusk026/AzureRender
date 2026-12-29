#include "AzureRenderApp.hpp"
#include "foundation/SettingRegistry.hpp"
#include "AzureRenderInternal.hpp"
#include "diagnostics/RuntimeDiagnostics.hpp"
#include "runtime/ScreenBlur.hpp"
#include "render/RenderContext.hpp"

#include <cstdint>

using namespace azurerender::internal;

void AzureRenderApp::openScreen() {
    azurerender::ScreenConfiguration config;
    config.format = gpu_.output().format;
    config.extent = renderExtent_;
    config.sampler = screenAttachmentSampler_;
    config.sampling = screenSampling_;
    if (engineSettings_) {
        config.bloomLevels = engineSettings_->get("render.bloomPyramidLevels").get<unsigned>();
        config.bloomBudget = engineSettings_->get("render.bloomBudgetMiB").get<unsigned>() * 1024ULL * 1024ULL;
        config.bloomSpread = engineSettings_->get("render.bloomSpread").get<float>();
        config.wideBloom = engineSettings_->get("render.bloomWide").get<bool>();
    }
    const auto grade = qa_.showcase ? postProcessRenderPass_ : spatialAntiAliasing_.at(0)->inputPass();
    config.passes = {grade, postProcessRenderPass_, qa_.showcase};
    azurerender::RenderContext context;
    buildRenderContext(context, &effectiveRenderSettings_, nullptr, false);
    renderPipeline_->openScreen(context, *sceneTargets_, config);
    const auto& fallback = renderPipeline_->screenStatus().bloomFallback;
    if (!fallback.empty())
        azurerender::RuntimeDiagnostics::instance().info("render", "Bloom pyramid unavailable: " + fallback);
}

azurerender::ScreenFrameInput AzureRenderApp::screenInputs(const azurerender::SceneFrameData& frame,
        const azurerender::RenderContext& context, VkBuffer readback) {
    azurerender::ScreenFrameInput input;
    const auto* runtime = activeRuntime();
    const auto& settings = *frame.renderSettings;
    const auto* world = runtime && !settings.diagnosticView ? &runtime->world() : nullptr;
    input.effects = screenEffects_.snapshot(world, world ? activeAssets() : nullptr,
                                            static_cast<float>(frame.timeSeconds), settings.featureSettings.get());
    input.hold = {runtime ? runtime->sceneRevision() : 0, renderExtent_.width, renderExtent_.height,
                  reinterpret_cast<std::uintptr_t>(runtime)};
    input.lens = settings.lens;
    input.uniformBlur = azurerender::applyScreenBlur(world, input.lens);
    applicationFrontend_->configureGrid(input.grid);
    if (settings.layered.view != 6) input.layers = gameUi_ ? gameUi_->layers() : layeredPreview_;
    const auto time = frame.simulationPresentationSeconds.value_or(frame.timeSeconds);
    input.effectTime = static_cast<float>(time);
    if (input.layers) {
        input.layerState = gameUi_ ? &gameUi_->layeredState() : layeredPreviewSample_.get();
        const auto path = gameUi_ ? std::filesystem::u8path(gameUiPath_) : layeredPreviewPath_;
        input.layerDirectory = path.parent_path();
        if (!gameUi_) input.effectTime = static_cast<float>(layeredPreviewSeconds_.value_or(time));
        if (input.layerState) input.effectTime = input.layerState->seconds.value_or(input.effectTime);
    }
    using Bloom = azurerender::DisplayPipelines::Bloom;
    if (previewBloomOnly_) input.bloom = Bloom::Isolated;
    if (qa_.effect.name == "bloom") {
        if (qa_.state == "isolation") input.bloom = Bloom::Isolated;
        else if (!qa_.effectEnabled()) input.bloom = Bloom::Disabled;
    }
    const auto image = context.imageIndex;
    input.spatial = qa_.showcase ? nullptr : spatialAntiAliasing_.at(image).get();
    if (!runOptions_.runtimeReportPath.empty()) input.upscaling = &sceneUpscaling_;
    input.submitted = frameExecution_.submitted();
    input.completed = frameExecution_.completed();
    if (hudEnabled_ || runOptions_.technicalSequence) {
        input.hudBuffer = uploadRing_.buffer();
        input.hudOffset = hudVertexOffsets_[context.currentFrame];
        input.hudCount = hudVertexCounts_[context.currentFrame];
    }
    auto& output = input.output;
    output.image = gpu_.output().images[image];
    output.extent = gpu_.output().extent;
    output.layout = gpu_.presentationOutputLayout();
    output.display = {postProcessRenderPass_, postProcessFramebuffers_[image], renderExtent_, {}};
    if (editorUiEnabled_) output.viewport = editorViewportImages_[image].image;
    output.present = gpu_.usesWindowSurface();
    output.readback = readback;
    output.timestamps = context.timestampQueryPool;
    if (gameUiRenderer_ && gameUi_) output.hud = [this](azurerender::rhi::ICommandRecorder& commands) {
        const auto before = gameUiRenderer_->drawCalls();
        gameUiRenderer_->record(commands);
        uiDrawCalls_ += gameUiRenderer_->drawCalls() - before;
    };
    output.interfacePass = [this, &context] {
        applicationFrontend_->recordInterface(context.commandBuffer, context.imageIndex);
    };
    return input;
}
