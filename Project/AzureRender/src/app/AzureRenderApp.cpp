#include "rhi/VulkanDepthBias.hpp"
#include "rhi/QueueOwnership.hpp"
#include "rhi/VulkanPipelineCache.hpp"
#include "runtime/InputPreferences.hpp"
#include "runtime/ProjectReferenceViews.hpp"
#include "runtime/ProjectSaveStore.hpp"
#include "app/LocalMediaService.hpp"
#include "foundation/FramePacing.hpp"
#include "platform/FramePacingTimer.hpp"
#include "assets/AssetDeformation.hpp"
#include "AzureRenderApp.hpp"
#include "app/ProjectRuntimeAssembly.hpp"
#if AZURE_WITH_EDITOR
#include "app/EditorHostState.hpp"
#include "app/EditorSceneReload.hpp"
#endif
#include "runtime/GameplayKeys.hpp"
#include "runtime/physics/PhysicsShapeFactory.hpp"
#if AZURE_WITH_EDITOR
#include "editor/EditorSession.hpp"
#include "editor/EditorAutomation.hpp"
#endif
#if AZURE_WITH_EDITOR
#include "editor/ImGuiEditorLayer.hpp"
#endif
#include "diagnostics/GpuCapabilityReport.hpp"
#include "diagnostics/RuntimeDiagnostics.hpp"
#include "extensions/ExtensionRegistry.hpp"
#include "extensions/ISceneRenderer.hpp"
#include "platform/GlfwFrontend.hpp"
#include "render/RendererCore.hpp"
#include "render/RenderContext.hpp"
#include "render/VisibilityPrototype.hpp"
#include "scene/TransformMath.hpp"
#include "scenes/BuiltinRendererCatalog.hpp"
#include "AzureRenderInternal.hpp"


#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstring>
#include <fstream>
#include <filesystem>
#include <functional>
#include <iomanip>
#include <iostream>
#include <limits>
#include <sstream>
#include <set>
#include <stdexcept>
#include <utility>
#include <unordered_map>

using namespace azurerender::internal;

namespace {
nlohmann::json animationObservation(const azurerender::NodeAnimationFrame& frame){
    nlohmann::json samples=nlohmann::json::array();
    for(const auto& sample:frame.samples)samples.push_back({{"clip",sample.clip},{"time",sample.time},
        {"weight",sample.weight},{"loop",sample.loop},{"duration",sample.duration}});
    return {{"node",frame.node},{"clip",frame.clip},{"time",frame.time},{"previousClip",frame.previousClip},
        {"blend",frame.blend},{"morph",frame.morph},{"samples",std::move(samples)}};
}

void destroyDebugUtilsMessenger(
    const VkInstance instance,
    const VkDebugUtilsMessengerEXT messenger) {
    const auto function = reinterpret_cast<PFN_vkDestroyDebugUtilsMessengerEXT>(
        vkGetInstanceProcAddr(instance, "vkDestroyDebugUtilsMessengerEXT"));
    if (function != nullptr) {
        function(instance, messenger, nullptr);
    }
}

}  // namespace

AzureRenderApp::AzureRenderApp() : AzureRenderApp(azurerender::makeGlfwHostFrontend) {}

AzureRenderApp::AzureRenderApp(azurerender::HostFrontendFactory frontendFactory)
    : frontendFactory_(std::move(frontendFactory)),applicationFrontend_(azurerender::makeApplicationFrontend(*this)) {
    if (!frontendFactory_) throw std::invalid_argument("A host frontend factory is required");
}

AzureRenderApp::~AzureRenderApp() {
    cleanup();
}

void AzureRenderApp::run(const AzureRenderOptions& options) {
    run(options, {});
}

void AzureRenderApp::run(const AzureRenderOptions& options, const std::filesystem::path& saveRoot) {
    runOptions_ = options;
    azurerender::ProjectReferenceViews referenceConfiguration;
#if AZURE_WITH_EDITOR
    if(options.editorSession)applyProjectReferenceViews(options.editorSession->referenceViews());
    else
#endif
    {
        if(!options.projectFile.empty()){
            const auto project=options.projectStartup?options.projectStartup->project():azurerender::Project::load(std::filesystem::u8path(options.projectFile));
            referenceConfiguration=azurerender::loadProjectReferenceViews(project);
        }
        applyProjectReferenceViews(referenceConfiguration);
    }
#if !AZURE_WITH_EDITOR
    if(!options.shaderReloadConfig.empty() || !options.previewViews.empty())throw std::invalid_argument("Developer rendering tools require the AzureRender host");
#endif
    azurerender::runtimeComponentRegistry().seal();
    kernel_.modules.add({"runtime.world",1,{},{}}, [this,&options](auto&) {
    if (options.sceneDocument.has_value() && !options.editorMode) kernel_.runtime.loadScene(*options.sceneDocument);
    kernel_.runtime.start();
    }, [this] { kernel_.runtime.stop(); });
    if(!options.projectFile.empty() && !options.editorMode)
    kernel_.modules.add({"runtime.project",1,{}, {"runtime.world"}}, [this,&options,&saveRoot,views=std::move(referenceConfiguration.views)](auto&) {
    if (options.projectStartup) {
        if (std::filesystem::weakly_canonical(std::filesystem::u8path(options.projectFile)) != options.projectStartup->project().file)
            throw std::invalid_argument("Prepared startup does not match the project entry");
        kernel_.levels = std::make_unique<azurerender::LevelSession>(*options.projectStartup, kernel_.runtime);
    } else {
        kernel_.levels = std::make_unique<azurerender::LevelSession>(azurerender::Project::load(std::filesystem::u8path(options.projectFile)), kernel_.runtime);
    }
    if (kernel_.levels) kernel_.game = std::make_unique<azurerender::GameRuntime>(kernel_.runtime,azurerender::application::systems(),azurerender::application::configuration(kernel_.levels->project()));
    if (kernel_.game) {
        kernel_.game->setReferenceViews(views);
        kernel_.game->physics().setMeshResolver(azurerender::collisionMeshAssets(kernel_.levels->assets()));
        kernel_.game->physics().validateScene(kernel_.runtime);
        kernel_.scripts = azurerender::application::scripts(kernel_.levels->project(),kernel_.runtime,*kernel_.game,kernel_.levels->assets());
        if (!saveRoot.empty()) {
            auto store=std::make_shared<azurerender::ProjectSaveStore>(saveRoot, kernel_.levels->project().id);
            auto media=std::make_shared<azurerender::LocalMediaService>(store);
            kernel_.scripts->setSaveStore(std::move(store));
            kernel_.scripts->setMediaService(media);
            kernel_.levels->assets().setReferenceResolver([media](const std::string& reference){return media->resolve(reference);});
        }
        kernel_.scripts->setLevelSession(*kernel_.levels);
        kernel_.game->setBeforeStep([this](double delta) { kernel_.scripts->fixedStep(delta); });
        kernel_.game->setEventHandler([this](const auto& event) { kernel_.scripts->dispatch(event); });
        kernel_.game->setInteractionHandler([this](const auto& event){kernel_.scripts->dispatchInteraction(event);});
    }
    if(kernel_.levels){kernel_.presentation=std::make_unique<azurerender::PresentationRuntime>(kernel_.runtime,kernel_.levels->assets());kernel_.scripts->setAudioTransport(*kernel_.presentation);}
    }, [this] {
        kernel_.scripts.reset(); kernel_.game.reset(); kernel_.presentation.reset(); kernel_.levels.reset();
    });
    kernel_.modules.start(kernel_.runtime);
    applicationFrontend_->configureAutomation();
    resourceLocator_ = azurerender::ResourceLocator(std::filesystem::u8path(options.resourceRoot));
    sceneResourcePaths_.reset();
    playerSceneSnapshots_.clear();playerRenderSceneCache_.clear();
    azurerender::loadShowcasePresetCatalog(resourceLocator_.showcaseLooks());
    azurerender::SceneView sceneView;
    sceneView.assetPath = resourceLocator_.resolveAsset(std::filesystem::u8path(options.assetPath)).u8string();
    sceneView.renderSettings = options.renderSettings;
    azurerender::RendererCoreBoundary::validateSceneView(sceneView);
    azurerender::validateRenderSettings(runOptions_.renderSettings);
    renderSettings_ = runOptions_.renderSettings;
#if defined(AZURERENDER_HAS_IMGUI)
    editorUiEnabled_ = runOptions_.editorSession != nullptr;
#endif
    fixedSimulation_ = runOptions_.captureFrameLimit > 0;
    fixedSimulationStarted_ = false;
    fixedSimulationTime_ = 0.0;
    fixedDeltaSeconds_ = 1.0F / static_cast<float>(runOptions_.captureFps);
    capturedFrames_ = 0;
    if (fixedSimulation_) {
        prepareCaptureDirectory();
    }
    if (!runOptions_.gpuTimingOutput.empty()
        && std::filesystem::exists(std::filesystem::u8path(runOptions_.gpuTimingOutput))) {
        throw std::runtime_error(
            "GPU timing output already exists; refusing to overwrite: "
            + runOptions_.gpuTimingOutput);
    }
    initializeSettings();
    if (runOptions_.qaShowcasePresentation) {
        const auto settings = azurerender::resolveRenderSettings(*engineSettings_, renderSettings_);
        if (runOptions_.editorMode || kernel_.levels
            || settings.sceneType != azurerender::SceneType::Character || settings.antiAliasing > 2) {
            throw std::invalid_argument("Showcase presentation requires standalone character capture with spatial anti-aliasing");
        }
    }
    initWindow();
    initVulkan(runOptions_.assetPath);
#if !AZURE_WITH_EDITOR
    if (auto* window = frontend_->nativeHandle()) {
        glfwSetCharCallback(window, [](GLFWwindow* source, unsigned int character) {
            auto* app = static_cast<AzureRenderApp*>(glfwGetWindowUserPointer(source));
            if (app && app->gameUi_) app->gameUi_->character(character);
        });
    }
#endif
    renderSettings_ = runOptions_.renderSettings;
    if(kernel_.levels){
        rendererResourceKey_=kernel_.levels->current().resourceKey;
        kernel_.levels->setPrepareHandler([this](const auto& level){prepareLevelRenderer(level);});
        kernel_.levels->setPreloadHandler([this](const auto& level){return preloadLevelRenderer(level);});
        kernel_.levels->setReadinessHandler([this](const auto& level){return (sceneRenderer_ && renderSettings_.pipeline==level.scene.renderSettings.pipeline && sceneRenderer_->name()==azurerender::BuiltinRendererCatalog::documentRendererId(level.scene.renderSettings,!level.scene.resources.empty()) && rendererResourceKey_==level.resourceKey) || (preparedRendererReady_ && preparedRenderSettings_.sceneType==level.scene.renderSettings.sceneType && preparedRenderSettings_.pipeline==level.scene.renderSettings.pipeline && preparedResourceKey_==level.resourceKey);});
    }
    if(!runOptions_.projectFile.empty())autoRotate_=false;
    if (runOptions_.portfolioMode) {
        activatePortfolioOrbit();
    }
    applicationFrontend_->attachSession();
    hudEnabled_ = runOptions_.hudEnabled;
#if !defined(AZURERENDER_HAS_IMGUI)
    hudEnabled_ = hudEnabled_ || runOptions_.editorMode;
#endif
    configureQaHarness();
    constexpr std::array<const char*, 5> kDiagnosticNames = {
        "Beauty",
        "World Normal",
        "Internal Outline",
        "Shadow Map",
        "Depth",
    };
    azurerender::RuntimeDiagnostics::instance().print(
        "render",
        std::string("Diagnostic view: ")
            + kDiagnosticNames[renderSettings_.diagnosticView]
            + ", stylized lighting: "
            + (renderSettings_.stylizedLightingEnabled ? "on" : "off")
            + ", internal outline: "
            + (renderSettings_.innerOutlineEnabled ? "on" : "off")
            + ", HUD: " + (hudEnabled_ ? "on" : "off"));
    initializeValidation();
    mainLoop(runOptions_.smokeFrameLimit);
    finishValidation();
    applicationFrontend_->detachSession();
}

void AzureRenderApp::fileDropCallback(GLFWwindow* window,int count,const char** paths) {
    auto* app=static_cast<AzureRenderApp*>(glfwGetWindowUserPointer(window));
    if(app&&app->frontend_)app->frontend_->recordFileDrop(count,paths);
}
void AzureRenderApp::createFrontend(const azurerender::HostFrontendConfig& config) {
    frontend_ = frontendFactory_(config);
    if (!frontend_) throw std::runtime_error("Host frontend factory returned no frontend");
}

void AzureRenderApp::initWindow() {
    azurerender::HostFrontendConfig config;
    config.width = runOptions_.width;
    config.height = runOptions_.height;
    config.resizable = !fixedSimulation_;
    // Deterministic capture uses a hidden surface so framebuffer dimensions
    // are not clamped by the Windows work area (required for native 2K/4K).
    config.visible = !fixedSimulation_;
    config.decorated = !fixedSimulation_;
    config.userPointer = this;
    config.framebufferSizeCallback = framebufferResizeCallback;
    config.keyCallback = keyCallback;
    config.scrollCallback = scrollCallback;
    config.dropCallback = fileDropCallback;
    createFrontend(config);
    if (!fixedSimulation_) {
        frontend_->applyWindowPresentation(
            static_cast<azurerender::WindowMode>(engineSettings_->get("runtime.windowMode").get<int>()),
            static_cast<azurerender::WindowResolution>(engineSettings_->get("runtime.windowResolution").get<int>()),
            engineSettings_->get("runtime.alwaysOnTop").get<bool>());
    }
    lastRotationTime_ = frontend_->timeSeconds();
    azurerender::RuntimeDiagnostics::instance().print(
        "input",
        "Controls: Space pause/resume, R auto rotate, "
        "1/2/3/4 full-body angles, 5 face close-up, "
        "6 portfolio orbit, "
        "Left/Right fine rotate, "
        "F1/F2/F3 showcase presets, "
        "F4 animation pause/resume, F11 animation restart, "
        "7/8 previous/next animation, 9 timeline status, "
        "0 diagnostic view, "
        "H HUD, "
        "F10 inner outlines, "
        "F9 style toggle, F7/F8 mask strength, "
        "F5/F6 band threshold, "
        "F12 screenshot");
}

void AzureRenderApp::initVulkan(const std::string& assetPath) {
    const auto phase = [](const char* name, auto&& initialize) {
        auto& diagnostics = azurerender::RuntimeDiagnostics::instance();
        diagnostics.info("startup", std::string("Starting ") + name);
        const auto started = std::chrono::steady_clock::now();
        initialize();
        const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - started).count();
        diagnostics.info("startup", std::string("Completed ") + name
            + " in " + std::to_string(elapsed) + " ms");
    };
    azurerender::RuntimeDiagnostics::instance().print(
        "gpu", "Validation layer: "
            + std::string(kEnableValidation ? "enabled" : "disabled"));
    createInstance();
    setupDebugMessenger();
    createSurface();
    pickPhysicalDevice();
    phase("logical device", [this] { createLogicalDevice(); });
    // The allocator must outlive every GPU resource, so it is created directly
    // after the device and torn down just before it.
    gpuAllocator_.initialize(
        instance_, physicalDevice_, device_, VK_API_VERSION_1_3);
    // 1 MiB per in-flight frame comfortably covers HUD vertices (288 KiB at
    // the vertex cap) and leaves headroom for upcoming uniform ring slices.
    uploadRing_.initialize(
        gpuAllocator_,
        1024 * 1024,
        kMaxFramesInFlight,
        uploadRingAlignment_);
    createCommandPool();
    try{
        const auto base=resourceLocator_.generatedCacheDirectory(std::filesystem::u8path(runOptions_.projectFile));
        const auto profile=azurerender::rhi::shaderCacheProfile(resourceLocator_.shaderDirectory());
        const auto directory=base.empty()||!profile?std::filesystem::path{}:base/"vulkan";
        pipelineCache_=std::make_unique<azurerender::rhi::VulkanPipelineCache>(device_,physicalDevice_,directory,azurerender::rhi::PipelineCacheLimits{},profile.value_or(0));
        azurerender::RuntimeDiagnostics::instance().info("startup","Pipeline cache loaded: bytes="+std::to_string(pipelineCache_->statistics().loadedBytes)+", state="+pipelineCache_->statistics().readState+", profile="+std::to_string(profile.value_or(0)));
    }catch(const std::exception&){pipelineCache_.reset();azurerender::RuntimeDiagnostics::instance().info("startup","Pipeline cache unavailable; using normal pipeline creation");}
    rhi_ = std::make_unique<azurerender::rhi::VulkanRhi>(
        device_, physicalDevice_, graphicsQueue_, commandPool_,
        gpuAllocator_, [] (VkPhysicalDevice physical) {VkPhysicalDeviceFeatures f{};vkGetPhysicalDeviceFeatures(physical,&f);return f.samplerAnisotropy==VK_TRUE;}(physicalDevice_), pipelineInspection_.get(), [] (VkPhysicalDevice physical) {VkPhysicalDeviceFeatures f{};vkGetPhysicalDeviceFeatures(physical,&f);return f.sampleRateShading==VK_TRUE;}(physicalDevice_),exactDepthBiasEnabled_,pipelineCache_?pipelineCache_->handle():VK_NULL_HANDLE, shaderFloatControls2Enabled_,dynamicRenderingEnabled_);
    createPostProcessDescriptorSetLayout();
    resolvedAssetPath_ = resourceLocator_.resolveAsset(std::filesystem::u8path(assetPath)).u8string();
    phase("shadow resources", [this] { createShadowResources(); });
    createSwapchain();
    if (fixedSimulation_
        && (swapchainExtent_.width != runOptions_.width
            || swapchainExtent_.height != runOptions_.height)) {
        throw std::runtime_error(
            "Capture framebuffer extent does not match requested resolution: "
            + std::to_string(swapchainExtent_.width) + "x"
            + std::to_string(swapchainExtent_.height) + " instead of "
            + std::to_string(runOptions_.width) + "x"
            + std::to_string(runOptions_.height));
    }
    createImageViews();
    createEditorViewportResources();
    createSceneColorResources();
    createDepthResources();
    createNormalResources();
    createRenderPass();
    createPostProcessRenderPass();
    createEditorUiRenderPass();
    phase("graphics pipelines", [this] { createGraphicsPipeline(); });
    createFramebuffers();
    createPostProcessFramebuffers();
    createEditorUiFramebuffers();
    createPostProcessDescriptorSets();
    createSwapchainSemaphores();
    createCommandBuffers();
    createSyncObjects();
    createTimestampQueryPools();
    phase("scene renderer", [this] { createSceneRenderer(); });
    phase("editor interface", [this] { initEditorUi(); });
    phase("developer views", [this] { applicationFrontend_->initializeDeveloperViews(); });
}

void AzureRenderApp::initEditorUi() { applicationFrontend_->initializeInterface(); }

void AzureRenderApp::mainLoop(const std::uint64_t smokeFrameLimit) {
    std::uint64_t renderedFrames = 0;
    const azurerender::FramePacingTimer pacingTimer;
    while (true) {
        if(applicationFrontend_->shouldClose())break;
        const auto hostFrameStart = std::chrono::steady_clock::now();
        applicationFrontend_->pollEvents();
        if(validation_)validation_->pump(gameplayFrame_);
        drawFrame();
        const double elapsed = std::chrono::duration<double>(std::chrono::steady_clock::now() - hostFrameStart).count();
        const auto maximumRate = effectiveFrameRateLimit();
        const double waitSeconds = azurerender::framePacingWaitSeconds(elapsed, maximumRate);
        if (waitSeconds > 0) {
            const auto waitStart = std::chrono::steady_clock::now();
            pacingTimer.waitFor(std::chrono::duration<double>(waitSeconds));
            framePacingWaitMilliseconds_ += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - waitStart).count();
            ++framePacingWaitFrames_;
        }
        ++renderedFrames;
        if (smokeFrameLimit > 0 && renderedFrames >= smokeFrameLimit) {
            if(validation_&&!validation_->complete())continue;
            if(!applicationFrontend_->automationComplete())continue;
            frontend_->requestClose();
        }
        if (fixedSimulation_
            && capturedFrames_ >= runOptions_.captureFrameLimit) {
            frontend_->requestClose();
        }
    }

#if AZURE_WITH_EDITOR
    discardEditorSceneReload();
#endif
    if (device_ != VK_NULL_HANDLE) {
        vkDeviceWaitIdle(device_);
    }
    if (runOptions_.gpuTimingEnabled) {
        for (std::size_t frame = 0;
             frame < kMaxFramesInFlight;
             ++frame) {
            collectGpuTiming(frame);
        }
        printGpuTimingSummary();
    }
#if AZURE_WITH_EDITOR
    finishDevtools();
#endif
    if (!runOptions_.runtimeReportPath.empty()) {
        nlohmann::json nodes = nlohmann::json::array();
        auto scene = kernel_.runtime.snapshotScene();
#if AZURE_WITH_EDITOR
        if(runOptions_.editorSession)scene=runOptions_.editorSession->viewScene();
#endif
        for (const auto& node : scene.nodes) nodes.push_back({{"id", node.id}, {"translation", node.translation}, {"visible", node.visible}});
        std::ofstream report(std::filesystem::u8path(runOptions_.runtimeReportPath));
        report << nlohmann::json{{"scene", scene.sceneId}, {"nodes", nodes}, {"levelRevision", kernel_.levels ? kernel_.levels->revision() : 0}, {"fixedSteps", kernel_.game ? kernel_.game->steps() : 0}, {"simulationMilliseconds", kernel_.game ? kernel_.game->simulationMilliseconds() : 0.0}, {"activeScripts", kernel_.scripts ? kernel_.scripts->activeCount() : 0}, {"scriptErrors", kernel_.scripts ? kernel_.scripts->errors() : std::vector<std::string>{}}}.dump(2);
        report.close();
        std::ifstream saved(std::filesystem::u8path(runOptions_.runtimeReportPath));nlohmann::json data;saved>>data;saved.close();
        if(sceneRenderer_){data["renderer"]=std::string(sceneRenderer_->name());if(const auto* state=sceneRenderer_->sceneState())data["renderProgress"]={{"samples",state->accumulatedSamples},{"target",state->targetSamples}};}
        data["uiDrawCalls"]=uiDrawCalls_;data["animationFrames"]=animationFrames_;data["audioStarts"]=audioStarts_;data["presentationErrors"]=presentationErrors_;
#if AZURE_WITH_EDITOR
        data["developer"]=editorState_->devtoolsReport;
#endif
        data["routeFrames"]=gameRouteFrames_;
        data["replayedActions"]=gameInputReplay_?gameInputReplay_->consumed():0;
        data["replayDelayedFrames"]=gameInputReplay_?gameInputReplay_->delayedFrames():0;
        data["animations"]=nlohmann::json::array();
        if(auto* presentation=activePresentation())for(const auto& animation:presentation->animations())
            data["animations"].push_back(animationObservation(animation));
#if AZURE_WITH_EDITOR
        data["editorPlaying"]=runOptions_.editorSession && runOptions_.editorSession->playing();if(editorState_->editorAutomation)data.update(editorState_->editorAutomation->report());
        data["editorPreviewFrames"]=editorPreviewFrames_;
        data["editorDebugLines"]=editorState_->editorLayer?editorState_->editorLayer->debugLineCount():0;
        if(editorState_->editorLayer)data["editorWorkspace"]=editorState_->editorLayer->workspaceSnapshot();
        if(runOptions_.editorSession) { data["gameBuildPassed"]=runOptions_.editorSession->buildResult().passed; data["gameBuildMilliseconds"]=runOptions_.editorSession->buildResult().milliseconds; }
#endif
        std::ofstream extended(std::filesystem::u8path(runOptions_.runtimeReportPath));extended<<data.dump(2);
        if (!extended) throw std::runtime_error("Cannot write runtime report");
    }
    kernel_.modules.stop();
    azurerender::RuntimeDiagnostics::instance().print(
        "render", "Rendered frames: " + std::to_string(renderedFrames));
    if (fixedSimulation_) {
        writeCaptureManifest(renderedFrames);
        azurerender::RuntimeDiagnostics::instance().print(
            "capture",
            "Captured frames: " + std::to_string(capturedFrames_) + " at "
                + std::to_string(runOptions_.captureFps) + " fps");
    }
}

void AzureRenderApp::createTemporalResources(){
    temporalReconstruction_.reset();sharedMotion_.reset();temporalFallback_.clear();temporalRequested_=effectiveRenderSettings_.antiAliasing==3;
    if(temporalRequested_)try{
        VkPhysicalDeviceProperties properties{};vkGetPhysicalDeviceProperties(physicalDevice_,&properties);
        if(properties.limits.maxPerStageDescriptorStorageBuffers<6)throw std::runtime_error("Temporal geometry requires six vertex storage bindings");
        if(std::uint64_t(sceneRenderExtent_.width)*sceneRenderExtent_.height>azurerender::TemporalReconstruction::kMaximumBytes/(azurerender::TemporalReconstruction::kBytesPerPixel+azurerender::TemporalReconstruction::kDisplayMaskBytesPerPixel))
            throw std::invalid_argument("Temporal resources exceed the combined view budget");
        std::vector<azurerender::TemporalSceneSource> sources;
        for(std::size_t i=0;i<sceneColorImages_.size();++i)sources.push_back({sceneColorImages_[i].image,sceneColorImageViews_[i],depthImages_[i].image,depthImageViews_[i],displayMaskImages_[i].image,displayMaskImageViews_[i]});
        std::string shaders=resourceLocator_.shaderDirectory().u8string();
#if AZURE_WITH_EDITOR
        if(!editorState_->activeShaderDirectory.empty())shaders=editorState_->activeShaderDirectory;
#endif
        std::vector<VkImageView> depths;for(const auto& source:sources)depths.push_back(source.depthView);
        sharedMotion_=std::make_unique<azurerender::MotionVectorTarget>(*rhi_,gpuAllocator_,sceneRenderExtent_,depthFormat_,depths);
        temporalReconstruction_=std::make_unique<azurerender::TemporalReconstruction>(*rhi_,gpuAllocator_,sceneRenderExtent_,depthFormat_,std::move(sources),shaders,sharedMotion_.get());
    }catch(const std::exception& error){temporalReconstruction_.reset();sharedMotion_.reset();temporalFallback_=error.what();azurerender::RuntimeDiagnostics::instance().info("render","Temporal AA spatial fallback: "+temporalFallback_);}
    updateTemporalDisplayDescriptors();
}
void AzureRenderApp::createMultisampleResources(){
    sceneMultisampling_.reset();multisampleFallback_.clear();multisampleRequested_=effectiveRenderSettings_.antiAliasing==4;
    azurerender::RenderContext context;buildRenderContext(context);
    if(multisampleRequested_&&sceneRenderer_){
        try{
            if(!sceneRenderer_->capabilities().supportsMultisampleShading)throw std::runtime_error("Renderer does not provide multisample shading");
            if(!rhi_->supportsSampleShading()||!context.descriptorLimits.standardSampleLocations)throw std::runtime_error("Device lacks enabled standard sample shading");
            std::vector<azurerender::SceneMultisampleDestination> destinations;
            for(std::size_t i=0;i<sceneColorImages_.size();++i)destinations.push_back({{sceneColorImages_[i].image,depthImages_[i].image,normalImages_[i].image,displayMaskImages_[i].image},
                {sceneColorImageViews_[i],depthImageViews_[i],normalImageViews_[i],displayMaskImageViews_[i]}});
            sceneMultisampling_=std::make_unique<azurerender::SceneMultisampling>(*rhi_,gpuAllocator_,sceneRenderExtent_,depthFormat_,normalFormat_,
                azurerender::SceneSecondaryResolve::Average,static_cast<std::uint32_t>(kMaxFramesInFlight),std::move(destinations),context.shaderDirectory);
        }catch(const std::exception& error){multisampleFallback_=error.what();azurerender::RuntimeDiagnostics::instance().info("render","Multisample AA spatial fallback: "+multisampleFallback_);}
    }
}
void AzureRenderApp::createSceneRenderer() {
    clearRoomGlitch();
    sceneResourcePaths_.reset();
    playerSceneSnapshots_.clear();playerRenderSceneCache_.clear();
    azurerender::RenderContext context;
    buildRenderContext(context);
    createTemporalResources();context.motionOutput=sharedMotion_.get();
    std::string rendererId =
        azurerender::sceneTypeName(renderSettings_.sceneType);
    if(context.sceneWorldCoordinates)
        rendererId=azurerender::BuiltinRendererCatalog::documentRendererId(
            renderSettings_.sceneType,!context.scene.resources.empty());
    sceneRenderer_ = azurerender::BuiltinRendererCatalog::createDocumentPipeline(renderSettings_, rendererId);
    const auto capabilities=sceneRenderer_->capabilities();
    azurerender::validateSceneRendererCapabilities(capabilities);
    createMultisampleResources();context.rasterizationSamples=sceneMultisampling_?azurerender::SceneMultisampling::kSamples:VK_SAMPLE_COUNT_1_BIT;
    context.sceneRenderPass=sceneMultisampling_?sceneMultisampling_->renderPass():renderPass_;
    if(sceneMultisampling_)context.scenePassDescription.reset();
#if AZURE_WITH_EDITOR
    if (runOptions_.editorSession) {
        if(!runOptions_.editorSession->playing()){
            runOptions_.editorSession->setViewportDiagnosticModes(capabilities.diagnosticViewNames);
        }
        const auto loadedScene = runOptions_.editorSession->viewScene();
        editorState_->rejectedEditorResources={};
        editorState_->preservingEditorScene=false;
        editorState_->editorDisplayedScene.reset();
        editorState_->editorRenderResources.load(loadedScene, [&] { sceneRenderer_->onLoad(context); });
    } else
#endif
    sceneRenderer_->onLoad(context);
    azurerender::RuntimeDiagnostics::instance().print(
        "render",
        "Scene renderer: " + std::string(sceneRenderer_->name())
            + " (sceneType=" + azurerender::sceneTypeName(
                                   renderSettings_.sceneType) + ")");
}

azurerender::scene::SceneDescription AzureRenderApp::resolveRenderDescription(
    const azurerender::SceneDocument& document) const {
#if AZURE_WITH_EDITOR
    const bool editing = runOptions_.editorSession && !runOptions_.editorSession->playing();
    auto description = editing ? azurerender::EditorRenderResourceState::describe(document) : document.renderDescription();
#else
    auto description = document.renderDescription();
#endif
    if (!sceneResourcePaths_) sceneResourcePaths_.emplace(resourceLocator_);
    std::vector<std::string> requested;
    requested.reserve(description.resources.size());
    for (const auto& resource : description.resources) requested.push_back(resource.path);
    auto resolved = sceneResourcePaths_->resolve(requested);
    for (std::size_t index = 0; index < description.resources.size(); ++index)
        description.resources[index].path.swap(resolved[index]);
    return description;
}

void AzureRenderApp::applyProjectReferenceViews(const azurerender::ProjectReferenceViews& configuration) {
    const auto& views=configuration.views;
    referenceCameraPrograms_=!views.empty();
    referenceSceneDepthPrograms_=std::any_of(views.begin(),views.end(),[](const auto& entry){return entry.second.produceSceneDepth;});
    referenceSceneVisibilityPrograms_=std::any_of(views.begin(),views.end(),[](const auto& entry){return entry.second.produceSceneVisibilityInputs;});
    referenceSceneObjectVisibilityPrograms_=std::any_of(views.begin(),views.end(),[](const auto& entry){return entry.second.objectVisibility.has_value();});
    referenceObjectVisibilityNumerics_=configuration.objectVisibilityProfile;
}

void AzureRenderApp::buildRenderContext(
    azurerender::RenderContext& context,const azurerender::RenderSettings* frameSettings,
    const azurerender::scene::SceneDescription* frameScene,bool includeScene) {
    context.device = device_;
    context.physicalDevice = physicalDevice_;
    context.graphicsQueue = graphicsQueue_;
    context.graphicsQueueFamily = graphicsQueueFamily_;
    context.computeQueue = computeQueue_;
    context.computeQueueFamily = computeQueueFamily_;
    context.commandPool = commandPool_;
    context.allocator = &gpuAllocator_;
    context.rhi = rhi_.get();
    context.bindlessTextures =
        bindlessTexturesSupported_ && !runOptions_.bindlessDisabled;
    context.rgba16fStorageImage = rgba16fStorageImageSupported_;
    context.computeShaders = computeShaderSupported_;
    context.computeSkinning =
        computeShaderSupported_ && !runOptions_.computeSkinningDisabled;
    context.cullingEnabled = !runOptions_.cullingDisabled;
    context.faceCullingEnabled = !runOptions_.qaDisableFaceCulling;
    context.depthTestEnabled = !runOptions_.qaDisableDepthTest;
    context.gpuCulling = computeShaderSupported_ && indirectFirstInstanceSupported_
        && !runOptions_.gpuCullingDisabled;
    context.multiDrawIndirect = multiDrawIndirectSupported_ && !runOptions_.multiDrawIndirectDisabled;
    VkPhysicalDeviceProperties indirectProperties{};
    vkGetPhysicalDeviceProperties(physicalDevice_, &indirectProperties);
    context.maxDrawIndirectCount = indirectProperties.limits.maxDrawIndirectCount;
    context.descriptorLimits = indirectProperties.limits;
    context.visibilityPrototype = context.gpuCulling && runOptions_.visibilityPrototype &&
        azurerender::VisibilityPrototype::supported(indirectProperties.limits);
    context.qaInstanceCount = std::max(runOptions_.instanceCount, 1U);
    context.maxFramesInFlight = kMaxFramesInFlight;
    context.preparationWorkers=runOptions_.parallelRecordingDisabled?nullptr:&recordingWorkers_;
    context.fragmentPrimitiveIdentity=fragmentPrimitiveIdentity_;
    context.fragmentStorageAtomics=fragmentStorageAtomics_;
    context.fragmentQuadControl=fragmentQuadControl_;
    context.renderExtent = sceneRenderExtent_;
    context.swapchainExtent = swapchainExtent_;
    context.sceneColorFormat = kHdrSceneColorFormat;
    context.depthFormat = depthFormat_;
    context.normalFormat = normalFormat_;
    context.displayMaskEnabled=!displayMaskImages_.empty();
    context.rasterizationSamples=sceneMultisampling_?azurerender::SceneMultisampling::kSamples:VK_SAMPLE_COUNT_1_BIT;
    context.sceneRenderPass = sceneMultisampling_?sceneMultisampling_->renderPass():renderPass_;
    context.scenePassDescription=sceneMultisampling_?nullptr:scenePassDescription_;
    context.postProcessRenderPass = postProcessRenderPass_;
    context.postProcessPipelineLayout = postProcessPipelineLayout_;
    context.postProcessDescriptorSetLayout = postProcessDescriptorSetLayout_;
    context.screenAttachmentSampler = screenAttachmentSampler_;
    context.shadowFormat = shadowFormat_;
    context.shadowRenderPass = shadowRenderPass_;
    context.shadowImage = shadowImage_.image;
    context.shadowFramebuffer = shadowFramebuffer_;
    context.shadowImageView = shadowImageView_;
    context.shadowSampler = shadowSampler_;
    context.shadowMapSize = kShadowMapSize;
    if(!includeScene){
        // Recording consumes the renderer's prepared immutable frame. Loading
        // and scene reuse retain their owned description through includeScene.
        context.scene={};context.sceneWorldCoordinates=frameScene!=nullptr;
    } else if (frameScene != nullptr) {
        // Frame preparation resolves resource paths once. Recording consumes
        // the same immutable scene that supplied the renderer update.
        context.scene = *frameScene;
        context.sceneWorldCoordinates = true;
    } else {
        const azurerender::SceneDocument* document = nullptr;
#if AZURE_WITH_EDITOR
        azurerender::SceneDocument editorDocument;
#endif
#if AZURE_WITH_EDITOR
        if (runOptions_.editorSession != nullptr) {
            editorDocument=runOptions_.editorSession->viewScene();document=&editorDocument;
        } else
#endif
        if (runOptions_.sceneDocument.has_value()) {
            document = &*runOptions_.sceneDocument;
        }
        if (document != nullptr) {
            context.scene = resolveRenderDescription(*document);
            context.sceneWorldCoordinates = true;
        } else {
            context.scene.resources.push_back({"asset-0", resolvedAssetPath_});
            azurerender::scene::SceneNodeDesc root{};
            root.resourceId = "asset-0";
            context.scene.nodes.push_back(std::move(root));
        }
    }
    context.shaderDirectory = resourceLocator_.shaderDirectory().u8string();
    context.referenceCameraPrograms=referenceCameraPrograms_;
    context.referenceSceneDepthPrograms=referenceSceneDepthPrograms_;
    context.referenceSceneVisibilityPrograms=referenceSceneVisibilityPrograms_;
    context.referenceSceneObjectVisibilityPrograms=referenceSceneObjectVisibilityPrograms_;
    context.referenceObjectVisibilityNumerics=referenceObjectVisibilityNumerics_;
#if AZURE_WITH_EDITOR
    if(!editorState_->activeShaderDirectory.empty())context.shaderDirectory=editorState_->activeShaderDirectory;
#endif
    context.environment.path = runOptions_.environmentPath;
    context.rampAtlasPath = resourceLocator_.rampAtlas().u8string();
    if(frameSettings)context.renderSettings=frameSettings;
    else {
        effectiveRenderSettings_=engineSettings_?azurerender::resolveRenderSettings(*engineSettings_,renderSettings_):renderSettings_;
        context.renderSettings=&effectiveRenderSettings_;
    }
    context.motionOutput=sharedMotion_.get();
}

void AzureRenderApp::buildSceneFrameData(
    azurerender::SceneFrameData& frame) {
    const double currentTime = frontend_->timeSeconds();
    const float rawDeltaSeconds = (fixedSimulation_ || runOptions_.fixedFrameStep)
        ? (fixedSimulationStarted_ ? fixedDeltaSeconds_ : 0.0F)
        : static_cast<float>(
              std::max(currentTime - lastRotationTime_, 0.0));
    auto* game=activeGame();
    if(game&&(gameInputReplay_||!runOptions_.gameActionsPath.empty())) {
        if(!gameInputReplay_){std::ifstream input(runOptions_.gameActionsPath);nlohmann::json document;input>>document;
            gameInputReplay_=azurerender::GameInputReplay::parse(document);}
        auto* levels=kernel_.levels.get();
#if AZURE_WITH_EDITOR
        if(runOptions_.editorSession)levels=runOptions_.editorSession->levels();
#endif
        gameInputReplay_->apply(gameplayFrame_,*game,levels);
    }
    bool runtimeOwnsInput=true;
#if AZURE_WITH_EDITOR
    if(runOptions_.editorSession)runtimeOwnsInput=!runOptions_.editorSession->simulating();
#endif
    if (game&&!gameInputReplay_&&runtimeOwnsInput) {
        const auto pointer = frontend_->pointerState();
        bool focused = pointer.focused;
        bool captureRequested = pointer.leftDown;
#if AZURE_WITH_EDITOR
        if (editorState_->editorLayer) {
            focused=focused&&editorState_->editorLayer->acceptsGameInput()&&activeRuntime()->state()==azurerender::RuntimeLifecycle::State::Running;
            captureRequested=editorState_->editorLayer->requestsGameCapture();
            if(!focused)gameViewportFocus_=false;
        }
#endif

        bool uiPointer=false;
#if AZURE_WITH_EDITOR
        if(!editorState_->editorLayer)
#endif
        if (gameUi_ && !pointer.captured) {
            uiPointer = gameUi_->wantsPointer(
                static_cast<int>(pointer.x * renderExtent_.width / std::max(pointer.width, 1)),
                static_cast<int>(pointer.y * renderExtent_.height / std::max(pointer.height, 1)));
        }
        if(focused&&captureRequested&&!uiPointer) gameViewportFocus_=true;
        focused=focused&&gameViewportFocus_&&!(gameUi_&&gameUi_->wantsKeyboard())&&!uiPointer;
        game->input().setFocused(focused);
        if(focused&&game->hasCamera()&&activeRuntime()->state()==azurerender::RuntimeLifecycle::State::Running){
            if(gameCursorPrimed_)game->cameraInput(static_cast<float>(pointer.x-gameCursorX_)*azurerender::cameraSensitivity(*engineSettings_),static_cast<float>(pointer.y-gameCursorY_)*azurerender::cameraSensitivity(*engineSettings_),0);
            gameCursorPrimed_=true;
            frontend_->setCursorCaptured(true);
        }else{gameCursorPrimed_=false;frontend_->setCursorCaptured(false);}
        gameCursorX_ = pointer.x;
        gameCursorY_ = pointer.y;
        for (int key : game->input().keys())
            game->input().key(key, frontend_->keyDown(key));
    }
    double elapsed=0;
#if AZURE_WITH_EDITOR
    if (runOptions_.editorSession) {
        // A level commit replaces the active UI document before its scripts take their first step.
        elapsed = runOptions_.editorSession->advance(rawDeltaSeconds, [this] { synchronizeGameUi(); });
    } else
#endif
    {elapsed=game?game->advance(rawDeltaSeconds):kernel_.runtime.beginFrame(rawDeltaSeconds);if(kernel_.presentation)kernel_.presentation->update(elapsed);}
    const float deltaSeconds=static_cast<float>(elapsed);
    std::optional<azurerender::SceneDocument> ownedGameScene;
    azurerender::SceneDocument* gameScene = nullptr;
    if(game) {
        if(runOptions_.sceneDocument.has_value()&&!runOptions_.editorMode) {
            game->renderScene(playerSceneScratch_,playerSceneSnapshots_);
            gameScene=&playerSceneScratch_;
        } else {
            ownedGameScene=game->renderScene();
            gameScene=&*ownedGameScene;
        }
    }
    std::shared_ptr<const azurerender::scene::SceneDescription> gameDescription;
    bool needsSceneSnapshot=runOptions_.sceneDocument.has_value()&&!runOptions_.editorMode;
#if AZURE_WITH_EDITOR
    needsSceneSnapshot=needsSceneSnapshot||static_cast<bool>(runOptions_.editorSession);
#endif
    if(gameScene&&needsSceneSnapshot){
        if(runOptions_.sceneDocument.has_value()&&!runOptions_.editorMode)gameDescription=playerRenderSceneCache_.prepare(*gameScene,
            playerSceneSnapshots_.sourceIdentity(*gameScene),[this](const auto& document){return resolveRenderDescription(document);});
        else gameDescription=std::make_shared<const azurerender::scene::SceneDescription>(resolveRenderDescription(*gameScene));
    }
    std::optional<azurerender::CameraViewDescriptor> gameView;
    bool sceneViewActive=false;
#if AZURE_WITH_EDITOR
    sceneViewActive=runOptions_.editorSession&&runOptions_.editorSession->editCameraActive();
#endif
    if(game&&(!qaHarnessEnabled_||qaCameraName_=="scene")&&!sceneViewActive){
        gameView=(gameDescription?game->renderCamera(*gameDescription):game->renderCamera(*gameScene)).view;
        const auto view=gameView.value_or(azurerender::CameraViewDescriptor{});
        cameraPosition_=view.position;cameraTarget_=view.target;autoRotate_=false;rotationAngle_=0;
    }
    if (runOptions_.qaCameraPose) {
        cameraPosition_ = runOptions_.qaCameraPose->position;
        cameraTarget_ = runOptions_.qaCameraPose->target;
        autoRotate_ = false;
        rotationAngle_ = 0;
    }
    if(auto* presentation=activePresentation()) {
        if (game && gameDescription) presentation->updateFootPlants(
            *gameDescription,game->physics(),elapsed,!runOptions_.runtimeReportPath.empty());
        frame.animations=presentation->animations();
    }
#if AZURE_WITH_EDITOR
    if(runOptions_.editorSession && runOptions_.editorSession->editCameraActive()){
        const auto previews=runOptions_.editorSession->animationFrames();
        frame.animations.insert(frame.animations.end(),previews.begin(),previews.end());editorPreviewFrames_+=previews.size();
    }
#endif
    if(game&&gameInputReplay_&&!runOptions_.runtimeReportPath.empty()&&gameRouteFrames_.size()<8192)
        gameRouteFrames_.push_back(observeGameState());
#if AZURE_WITH_EDITOR
    if(runOptions_.editorSession){
        if(gameScene)frame.sceneSnapshot=gameDescription;
        else if (editorState_->preservingEditorScene && editorState_->editorDisplayedScene) frame.sceneSnapshot=editorState_->editorDisplayedScene;
        else {
            frame.sceneSnapshot=std::make_shared<const azurerender::scene::SceneDescription>(
                resolveRenderDescription(runOptions_.editorSession->viewScene()));
            editorState_->editorDisplayedScene=frame.sceneSnapshot;
        }
    }
#endif
    pausedTimeOffset_ += static_cast<double>(rawDeltaSeconds - deltaSeconds);
    if (runOptions_.sceneDocument.has_value() && !runOptions_.editorMode) {
        if(gameScene)playerSceneSnapshots_.exchange(*runOptions_.sceneDocument,*gameScene);
        else {
            kernel_.runtime.snapshotScene(playerSceneScratch_,playerSceneSnapshots_);
            playerSceneSnapshots_.exchange(*runOptions_.sceneDocument,playerSceneScratch_);
        }
    }
    if (runOptions_.sceneDocument.has_value() && !runOptions_.editorMode)
        frame.sceneSnapshot = gameDescription?gameDescription:playerRenderSceneCache_.prepare(*runOptions_.sceneDocument,
            playerSceneSnapshots_.sourceIdentity(*runOptions_.sceneDocument),[this](const auto& document){return resolveRenderDescription(document);});
    fixedSimulationStarted_ = true;
    lastRotationTime_ = currentTime;
    if (autoRotate_) {
        rotationAngle_ += deltaSeconds * rotationSpeed_;
    }
    frame.deltaSeconds = deltaSeconds;
    if (fixedSimulation_ || runOptions_.fixedFrameStep) {
        fixedSimulationTime_ += deltaSeconds;
        frame.timeSeconds = fixedSimulationTime_;
    } else {
        frame.timeSeconds = currentTime - pausedTimeOffset_;
    }
    frame.simulationPresentationSeconds=game?std::optional<double>(game->presentationSeconds()):std::nullopt;
    effectiveRenderSettings_=azurerender::resolveRenderSettings(*engineSettings_,renderSettings_);
    effectiveRenderSettings_.characterPresentation.showcaseBackdrop = runOptions_.qaShowcasePresentation;
    if(qaIsolationMode_>0 && !runOptions_.qaShowcasePresentation){
        // Apply component transfer after final frame-setting resolution.
        // Authored grades remain in the scene document and setting layers.
        effectiveRenderSettings_.grade=azurerender::GradeSettings{};
        effectiveRenderSettings_.grade.exposureEv=runOptions_.qaExposureEv.value_or(0.F);
        effectiveRenderSettings_.grade.toneMappingEnabled=false;
        effectiveRenderSettings_.bloom.enabled=false;
    }
#if AZURE_WITH_EDITOR
    if(runOptions_.editorSession && runOptions_.editorSession->editCameraActive()){
        auto& session=*runOptions_.editorSession;session.synchronizeViewportCamera(cameraPosition_,cameraTarget_);
        effectiveRenderSettings_.cameraView=session.viewportView();effectiveRenderSettings_.cameraNear=session.viewportView().nearPlane;effectiveRenderSettings_.cameraFar=session.viewportView().farPlane;
    }
#endif
    azurerender::CameraViewDescriptor fallback;
    fallback.position=cameraPosition_;fallback.target=cameraTarget_;
    fallback.nearPlane=effectiveRenderSettings_.cameraNear;fallback.farPlane=effectiveRenderSettings_.cameraFar;
    if (runOptions_.qaCameraPose) {
        auto view = *runOptions_.qaCameraPose;
        view.nearPlane = gameView ? gameView->nearPlane : fallback.nearPlane;
        view.farPlane = gameView ? gameView->farPlane : fallback.farPlane;
        gameView = view;
    }
    const auto editingView=sceneViewActive?effectiveRenderSettings_.cameraView:std::optional<azurerender::CameraViewDescriptor>{};
    frame.camera=azurerender::selectRenderCamera(editingView,gameView,fallback);
    if(sceneRenderer_&&(frame.camera.view.projectionOffsetX!=0||frame.camera.view.projectionOffsetY!=0||frame.camera.view.referenceCalibration))
        azurerender::validateSceneRendererCamera(sceneRenderer_->capabilities(),frame.camera.view);
    effectiveRenderSettings_.cameraView=frame.camera.view;
    if (runOptions_.qaShowcasePresentation
        && frame.camera.source == azurerender::RenderCameraSource::Fallback) {
        // The fixed showcase lens scales the two projection coefficients after construction.
        effectiveRenderSettings_.cameraView.reset();
    }
    effectiveRenderSettings_.cameraNear=frame.camera.view.nearPlane;
    effectiveRenderSettings_.cameraFar=frame.camera.view.farPlane;
    effectiveRenderSettings_.shadowDistance=std::clamp(effectiveRenderSettings_.shadowDistance,
        frame.camera.view.nearPlane+(frame.camera.view.farPlane-frame.camera.view.nearPlane)*.001F,frame.camera.view.farPlane);
    frame.renderSettings = &effectiveRenderSettings_;
    frame.cameraPosition[0] = cameraPosition_[0];
    frame.cameraPosition[1] = cameraPosition_[1];
    frame.cameraPosition[2] = cameraPosition_[2];
    frame.cameraTarget[0] = cameraTarget_[0];
    frame.cameraTarget[1] = cameraTarget_[1];
    frame.cameraTarget[2] = cameraTarget_[2];
    frame.rotationAngle = rotationAngle_;
    frame.qaIsolationMode = qaIsolationMode_;
    frame.qaEffectMode = qaEffectMode_;
    frame.qaEffectEnabled = qaEffectEnabled_;
    frame.qaHarnessEnabled = qaHarnessEnabled_;
    frame.qaLightScan = runOptions_.qaLightScan;
    frame.capturedFrames = capturedFrames_;
    frame.captureFps = runOptions_.captureFps;
    frame.captureActive = fixedSimulation_;
    frame.technicalSequence = runOptions_.technicalSequence;
    frame.technicalSequenceChapter = technicalSequenceChapter_;
    frame.currentFrame = static_cast<std::uint32_t>(currentFrame_);
    frame.selectedPrimitiveIndex = selectedPrimitiveIndex_;
    frame.gizmoActive =
        selectedPrimitiveIndex_ >= 0
        && runOptions_.editorSession != nullptr;
#if AZURE_WITH_EDITOR
    if (runOptions_.editorSession != nullptr) {
        if(runOptions_.editorSession->playing())frame.gizmoActive=false;
        const azurerender::EditorContext& editorContext =
            runOptions_.editorSession->context();
        const std::array<float, 3> translation =
            editorContext.gizmoTranslation();
        const std::array<float, 3> rotation =
            editorContext.gizmoRotation();
        const std::array<float, 3> scale = editorContext.gizmoScale();
        frame.gizmoTranslation[0] = translation[0];
        frame.gizmoTranslation[1] = translation[1];
        frame.gizmoTranslation[2] = translation[2];
        frame.gizmoRotation[0] = rotation[0];
        frame.gizmoRotation[1] = rotation[1];
        frame.gizmoRotation[2] = rotation[2];
        frame.gizmoScale[0] = scale[0];
        frame.gizmoScale[1] = scale[1];
        frame.gizmoScale[2] = scale[2];
    }
#endif
    frame.swapchainWidth = sceneRenderExtent_.width;
    frame.swapchainHeight = sceneRenderExtent_.height;
}

void AzureRenderApp::activatePortfolioOrbit() {
    constexpr float kTwoPi = 6.28318530717958647692F;
    constexpr float kCharacterTurntablePeriodSeconds = 16.0F;
    rotationAngle_ = renderSettings_.sceneType == azurerender::SceneType::Character
        ? kTwoPi * 0.75F
        : 0.0F;
    // Every character showcase segment completes one deterministic turn in
    // sixteen seconds. Keep the approved black-hole motion unchanged.
    rotationSpeed_ = renderSettings_.sceneType == azurerender::SceneType::Character
        ? kTwoPi / kCharacterTurntablePeriodSeconds
        : 0.20F;
    cameraPosition_ = {0.0F, 1.18F, 3.55F};
    cameraTarget_ = {0.0F, 0.12F, 0.0F};
    azurerender::applyShowcasePresetLook(renderSettings_, 1);
    autoRotate_ = true;
    if (sceneRenderer_ != nullptr) {
        sceneRenderer_->restartPlayback();
    }
    azurerender::RuntimeDiagnostics::instance().print(
        "input", "View preset: 6 (portfolio orbit, Endfield Industrial)");
}

void AzureRenderApp::configureQaHarness() {
    qaHarnessEnabled_ = !runOptions_.qaCamera.empty()
        || runOptions_.qaLightScan
        || runOptions_.qaAnimation
        || !runOptions_.qaLight.empty()
        || !runOptions_.qaEffect.empty()
        || !runOptions_.qaEffectState.empty()
        || !runOptions_.qaIsolation.empty();
    // FYP render-path selection: map the CLI name to the settings enum.
    // Runs before the QA early-return so --render-path works standalone.
    if (!runOptions_.renderPathName.empty()) {
        if (runOptions_.renderPathName == "subpasses") {
            renderSettings_.renderPath =
                azurerender::RenderSettings::RenderPath::Subpasses;
        } else if (runOptions_.renderPathName == "dynamic") {
            renderSettings_.renderPath =
                azurerender::RenderSettings::RenderPath::DynamicRendering;
        } else {
            renderSettings_.renderPath =
                azurerender::RenderSettings::RenderPath::Traditional;
        }
        azurerender::RuntimeDiagnostics::instance().print(
            "render",
            "Render path: " + runOptions_.renderPathName);
    }
    if (!qaHarnessEnabled_) {
        return;
    }

    constexpr float kPi = 3.14159265358979323846F;
    qaCameraName_ = runOptions_.qaCamera.empty()
        ? "full-body-front"
        : runOptions_.qaCamera;
    if (qaCameraName_ == "scene") {
        // The runtime camera and authored world transform remain authoritative.
    } else if (qaCameraName_ == "full-body-front") {
        if (!runOptions_.portfolioMode) {
            rotationAngle_ = 0.0F;
        }
        cameraPosition_ = {0.0F, 1.18F, 3.55F};
        cameraTarget_ = {0.0F, 0.12F, 0.0F};
        if (runOptions_.sceneDocument && sceneRenderer_ && sceneRenderer_->sceneState()
            && sceneRenderer_->sceneState()->asset) {
            const auto& asset = *sceneRenderer_->sceneState()->asset;
            const auto scene = resolveRenderDescription(*runOptions_.sceneDocument);
            const auto transforms = azurerender::scene::resolveNodeWorldTransforms(scene);
            for (std::size_t index = 0; index < scene.nodes.size(); ++index) {
                if (scene.resources.empty() || scene.nodes[index].resourceId != scene.resources.front().id
                    || !scene.nodes[index].visible) continue;
                const auto& matrix = transforms[index];
                const std::array<float, 3> center{
                    (asset.boundsMin[0] + asset.boundsMax[0]) * 0.5F,
                    (asset.boundsMin[1] + asset.boundsMax[1]) * 0.5F,
                    (asset.boundsMin[2] + asset.boundsMax[2]) * 0.5F};
                for (unsigned axis = 0; axis < 3; ++axis)
                    cameraTarget_[axis] = static_cast<float>(matrix[axis] * center[0]
                        + matrix[4 + axis] * center[1] + matrix[8 + axis] * center[2] + matrix[12 + axis]);
                cameraPosition_ = {cameraTarget_[0], cameraTarget_[1] + 1.06F, cameraTarget_[2] + 3.55F};
                break;
            }
        }
        // An isolation pass implicitly selects this QA camera. Preserve the
        // portfolio turntable in that combined mode so diagnostic segments
        // follow the same orbit as Beauty instead of silently becoming still.
        autoRotate_ = runOptions_.portfolioMode;
    } else if (qaCameraName_ == "face-front") {
        rotationAngle_ = kPi * 0.25F;
        cameraPosition_ = {0.915F, 1.507F, 1.046F};
        cameraTarget_ = {0.0F, 0.82F, 0.0F};
        autoRotate_ = false;
    } else if (qaCameraName_ == "face-three-quarter" || qaCameraName_ == "face-three-quarter-left") {
        rotationAngle_ = kPi * 0.40F;
        cameraPosition_ = {0.915F, 1.507F, 1.046F};
        cameraTarget_ = {0.0F, 0.82F, 0.0F};
        autoRotate_ = false;
    } else if (qaCameraName_ == "face-three-quarter-right"
               || qaCameraName_ == "face-side-left" || qaCameraName_ == "face-side-right") {
        rotationAngle_ = kPi * (qaCameraName_ == "face-three-quarter-right" ? 0.10F
            : qaCameraName_ == "face-side-left" ? 0.75F : -0.25F);
        cameraPosition_ = {0.915F, 1.507F, 1.046F};
        cameraTarget_ = {0.0F, 0.82F, 0.0F};
        autoRotate_ = false;
    } else if (qaCameraName_ == "back-detail") {
        rotationAngle_ = kPi * 1.25F;
        cameraPosition_ = {1.45F, 1.58F, 1.72F};
        cameraTarget_ = {0.0F, 0.38F, 0.0F};
        autoRotate_ = false;
    } else if (qaCameraName_ == "lighting-sweep") {
        rotationAngle_ = 0.0F;
        cameraPosition_ = {0.0F, 1.18F, 3.55F};
        cameraTarget_ = {0.0F, 0.12F, 0.0F};
        rotationSpeed_ = 0.60F;
        autoRotate_ = true;
    } else {
        throw std::invalid_argument(
            "Unknown --qa-camera: " + qaCameraName_);
    }

    qaLightName_ = runOptions_.qaLight.empty()
        ? "stylized-key"
        : runOptions_.qaLight;
    if (qaLightName_ == "scene") {
        // Component diagnostics evaluate the scene's existing lighting settings.
    } else if (qaLightName_ == "neutral-material") {
        azurerender::applyShowcasePresetLook(renderSettings_, 2);
    } else if (qaLightName_ == "stylized-key") {
        azurerender::applyShowcasePresetLook(renderSettings_, 1);
    } else if (qaLightName_ == "specular-rim") {
        azurerender::applyShowcasePresetLook(renderSettings_, 3);
    } else if (qaLightName_ == "rear-emissive") {
        azurerender::applyShowcasePresetLook(renderSettings_, 4);
    } else {
        throw std::invalid_argument(
            "Unknown --qa-light: " + qaLightName_);
    }
    // Explicit CLI feature disables remain authoritative when a QA camera or
    // light selects a complete look preset.
    if (!runOptions_.renderSettings.stylizedLightingEnabled) {
        renderSettings_.stylizedLightingEnabled = false;
    }
    if (qaLightName_ != "scene")
        renderSettings_.antiAliasing=runOptions_.renderSettings.antiAliasing;
    if (!runOptions_.renderSettings.innerOutlineEnabled) {
        renderSettings_.innerOutlineEnabled = false;
    }

    qaEffectName_ = runOptions_.qaEffect.empty()
        ? "none"
        : runOptions_.qaEffect;
    constexpr std::array<const char*, 11> kEffectNames = {
        "none", "toon", "shadow", "hair-kk", "rim", "specular",
        "emissive", "outline", "face-sdf", "overlay", "bloom",
    };
    const auto effect = std::find(
        kEffectNames.begin(), kEffectNames.end(), qaEffectName_);
    if (effect == kEffectNames.end()) {
        throw std::invalid_argument(
            "Unknown --qa-effect: " + qaEffectName_);
    }
    qaEffectMode_ = static_cast<std::uint32_t>(
        std::distance(kEffectNames.begin(), effect));

    qaEffectStateName_ = runOptions_.qaEffectState.empty()
        ? "enabled"
        : runOptions_.qaEffectState;
    if (qaEffectStateName_ != "enabled"
        && qaEffectStateName_ != "disabled"
        && qaEffectStateName_ != "isolation") {
        throw std::invalid_argument(
            "Unknown --qa-effect-state: " + qaEffectStateName_);
    }
    qaEffectEnabled_ = qaEffectStateName_ != "disabled";

    qaIsolationName_ = runOptions_.qaIsolation.empty()
        ? "beauty"
        : runOptions_.qaIsolation;

    constexpr std::array<const char*, 28> kIsolationNames = {
        "beauty", "albedo", "world-normal", "depth", "diffuse-band",
        "shadow-visibility", "hair-kk", "rim", "specular", "emissive",
        "outline", "shadow-map", "material-id", "style-mask", "ambient",
        "direct-diffuse", "shadow-tint", "face-sdf", "overlay", "bloom",
        "brow-mask", "roughness", "metallic", "direct-specular", "reflection", "shaded-normal", "shadow-color", "object-shadow-visibility",
    };
    const auto isolation = std::find(
        kIsolationNames.begin(), kIsolationNames.end(), qaIsolationName_);
    if (isolation == kIsolationNames.end()) {
        throw std::invalid_argument(
            "Unknown --qa-isolation: " + qaIsolationName_);
    }
    const std::uint32_t isolationIndex = static_cast<std::uint32_t>(
        std::distance(kIsolationNames.begin(), isolation));
    constexpr std::array<std::uint32_t, 28> kPostProcessViews = {
        0, 0, 1, 4, 0, 0, 0, 0, 0, 0, 2, 3, 0, 0, 0, 0, 0, 0, 0, 0,
    };
    constexpr std::array<std::uint32_t, 28> kShaderIsolationModes = {
        0, 1, 0, 0, 2, 3, 4, 5, 6, 7, 0, 0, 8, 9, 10, 11, 12, 13, 14, 15, 16,
        17, 18, 19, 20, 21, 22, 23,
    };
    renderSettings_.diagnosticView = kPostProcessViews[isolationIndex];
    qaIsolationMode_ = kShaderIsolationModes[isolationIndex];

    if (qaEffectStateName_ == "isolation") {
        constexpr std::array<std::uint32_t, 11> kEffectIsolationModes = {
            0, 2, 3, 4, 5, 6, 7, 0, 13, 14, 15,
        };
        qaIsolationMode_ = kEffectIsolationModes[qaEffectMode_];
        qaIsolationName_ = qaEffectName_;
        if (qaEffectName_ == "outline") {
            renderSettings_.diagnosticView = 2;
            qaIsolationName_ = "outline";
        } else {
            renderSettings_.diagnosticView = 0;
        }
    }
    if (qaIsolationMode_ > 0) {
        // Component isolation excludes both outline paths.
        if (!runOptions_.qaShowcasePresentation) {
            renderSettings_.characterPresentation.backgroundEnabled = false;
        }
        renderSettings_.innerOutlineEnabled = false;
        renderSettings_.silhouetteOutlineEnabled = false;
    }
    if (qaEffectName_ == "outline") {
        renderSettings_.innerOutlineEnabled = qaEffectEnabled_;
        renderSettings_.silhouetteOutlineEnabled = qaEffectEnabled_;
    }
    if (sceneRenderer_ != nullptr && qaCameraName_ != "lighting-sweep" && !runOptions_.qaAnimation) {
        sceneRenderer_->setPlaybackPlaying(false);
    }
    azurerender::RuntimeDiagnostics::instance().print(
        "qa",
        std::string("CQ-0 QA: camera=") + qaCameraName_
            + ", light=" + qaLightName_
            + ", effect=" + qaEffectName_
            + ", state=" + qaEffectStateName_
            + ", isolation=" + qaIsolationName_);
}

void AzureRenderApp::updateTechnicalSequenceState(
    const std::uint64_t frameIndex) {
    if (!runOptions_.technicalSequence) {
        return;
    }
    const std::uint64_t chapterFrames =
        runOptions_.captureFrameLimit / 5;
    const std::uint32_t chapter = static_cast<std::uint32_t>(
        std::min<std::uint64_t>(
            frameIndex / chapterFrames,
            4));
    constexpr std::array<std::uint32_t, 5> kDiagnosticViews = {
        0,
        1,
        2,
        3,
        0,
    };
    constexpr std::array<bool, 5> kHudStates = {
        false,
        false,
        false,
        false,
        true,
    };
    constexpr std::array<const char*, 5> kChapterNames = {
        "Beauty",
        "World Normal",
        "Internal Outline",
        "Shadow Map",
        "Beauty + HUD",
    };
    renderSettings_.diagnosticView = kDiagnosticViews[chapter];
    hudEnabled_ = kHudStates[chapter];
    renderSettings_.stylizedLightingEnabled = true;
    renderSettings_.innerOutlineEnabled = true;
    if (technicalSequenceChapter_ != chapter) {
        technicalSequenceChapter_ = chapter;
        const double chapterTime =
            static_cast<double>(frameIndex)
            / static_cast<double>(runOptions_.captureFps);
        azurerender::RuntimeDiagnostics::instance().print(
            "capture",
            "Technical chapter " + std::to_string(chapter + 1) + "/5: "
                + kChapterNames[chapter] + " at frame "
                + std::to_string(frameIndex) + " ("
                + std::to_string(chapterTime) + " s)");
    }
}

void AzureRenderApp::cleanup() {
    if(validation_)validation_->stop();
#if AZURE_WITH_EDITOR
    if(runOptions_.editorSession)runOptions_.editorSession->setPlacementRaycast({});
    if(runOptions_.editorSession && runOptions_.editorSession->playing())static_cast<void>(runOptions_.editorSession->execute(azurerender::EditorCommand::Stop));
    if(editorState_->shaderReloader)editorState_->shaderReloader->cancel();
    discardEditorSceneReload();
#endif
    kernel_.modules.stop();
    if (device_ != VK_NULL_HANDLE) {
        vkDeviceWaitIdle(device_);
        clearRoomGlitch();
        releasePreparedGlitchView();
#if AZURE_WITH_EDITOR
        editorState_->shaderReloader.reset();
        if(runOptions_.editorSession)runOptions_.editorSession->setDeveloperServices({});
        editorState_->thumbnails.reset();editorState_->renderViews.reset();
#endif
        gameUi_.reset();gameUiRenderer_.reset();
        workerCommandPools_.reset();
#if AZURE_WITH_EDITOR
        if (editorState_->editorLayer != nullptr) {
            editorState_->editorLayer->shutdownVulkan();
        }
#endif
        if(preparedRenderer_){azurerender::RenderContext context;buildRenderContext(context);preparedRenderer_->onUnload(context);preparedRenderer_.reset();}
        cleanupSwapchain();
        if (sceneRenderer_ != nullptr) {
            azurerender::RenderContext unloadContext;
            buildRenderContext(unloadContext);
            sceneRenderer_->onUnload(unloadContext);
            sceneRenderer_.reset();
        }

        for (const auto semaphore : imageAvailableSemaphores_) {
            vkDestroySemaphore(device_, semaphore, nullptr);
        }
        for (const auto fence : inFlightFences_) {
            vkDestroyFence(device_, fence, nullptr);
        }
        for (const VkQueryPool pool : timestampQueryPools_) {
            vkDestroyQueryPool(device_, pool, nullptr);
        }
        timestampQueryPools_.clear();

        if (screenAttachmentSampler_ != VK_NULL_HANDLE) {
            vkDestroySampler(device_, screenAttachmentSampler_, nullptr);
        }
        if (postProcessDescriptorSetLayout_ != VK_NULL_HANDLE) {
            vkDestroyDescriptorSetLayout(
                device_,
                postProcessDescriptorSetLayout_,
                nullptr);
        }
        for (auto& queues : graphQueues_) queues.reset();
        viewGraphPool_.reset();
        capturePool_.reset();
        uploadRing_.shutdown();
        if (shadowFramebuffer_ != VK_NULL_HANDLE) {
            vkDestroyFramebuffer(device_, shadowFramebuffer_, nullptr);
        }
        if (shadowRenderPass_ != VK_NULL_HANDLE) {
            vkDestroyRenderPass(device_, shadowRenderPass_, nullptr);
        }
        if (shadowSampler_ != VK_NULL_HANDLE) {
            vkDestroySampler(device_, shadowSampler_, nullptr);
        }
        if (shadowImageView_ != VK_NULL_HANDLE) {
            vkDestroyImageView(device_, shadowImageView_, nullptr);
        }
        gpuAllocator_.destroyImage(shadowImage_);
        if (commandPool_ != VK_NULL_HANDLE) {
            vkDestroyCommandPool(device_, commandPool_, nullptr);
        }
        const auto cacheUsage=rhi_?rhi_->pipelineCacheUsage():azurerender::rhi::VulkanRhi::CacheUsage{};
        rhi_.reset();
        if(pipelineCache_){
            const bool allCacheHits = cacheUsage.requests != 0 && cacheUsage.feedback == cacheUsage.requests
                && cacheUsage.hits == cacheUsage.requests;
            if (!allCacheHits || !pipelineCache_->retainLoadedCache())
                pipelineCache_->flush();
            const auto& cache=pipelineCache_->statistics();
            azurerender::RuntimeDiagnostics::instance().info("startup","Pipeline cache saved: bytes="+std::to_string(cache.writtenBytes)+", state="+cache.writeState+", requests="+std::to_string(cacheUsage.requests)+", hits="+std::to_string(cacheUsage.hits)+", feedback="+std::to_string(cacheUsage.feedback));
            pipelineCache_.reset();
        }
        const auto& unloaded = gpuAllocator_.statistics();
        azurerender::RuntimeDiagnostics::instance().print(
            "render", "Allocator after unload: buffers=" + std::to_string(unloaded.liveBuffers)
                + " images=" + std::to_string(unloaded.liveImages));
        gpuAllocator_.shutdown();
        vkDestroyDevice(device_, nullptr);
        device_ = VK_NULL_HANDLE;
    }

    if (surface_ != VK_NULL_HANDLE && instance_ != VK_NULL_HANDLE) {
        vkDestroySurfaceKHR(instance_, surface_, nullptr);
        surface_ = VK_NULL_HANDLE;
    }
    if (debugMessenger_ != VK_NULL_HANDLE && instance_ != VK_NULL_HANDLE) {
        destroyDebugUtilsMessenger(instance_, debugMessenger_);
        debugMessenger_ = VK_NULL_HANDLE;
    }
    if (instance_ != VK_NULL_HANDLE) {
        vkDestroyInstance(instance_, nullptr);
        instance_ = VK_NULL_HANDLE;
    }
    frontend_.reset();
#if AZURE_WITH_EDITOR
    editorState_->editorLayer.reset();
#endif
}

void AzureRenderApp::scrollCallback(GLFWwindow* window, double x, double y) {
    auto* app = static_cast<AzureRenderApp*>(glfwGetWindowUserPointer(window));
    if (!app) return;

    const auto pointer = app->frontend_->pointerState();
#if AZURE_WITH_EDITOR
    if (app->editorState_->editorLayer) {
        // ImGui delivers uncaptured editor input through the preview viewport.
        if (!pointer.captured || !app->editorState_->editorLayer->acceptsGameInput() || !app->gameViewportFocus_) return;
    }
#endif
    if (app->gameUi_ && !pointer.captured) {
        if (pointer.width > 0 && pointer.height > 0) {
            const auto pixelX = static_cast<int>(pointer.x * app->renderExtent_.width / pointer.width);
            const auto pixelY = static_cast<int>(pointer.y * app->renderExtent_.height / pointer.height);
            if (app->gameUi_->wheel(pixelX, pixelY, static_cast<float>(x), static_cast<float>(y))) return;
        }
    }
    if (auto* game = app->activeGame()) game->cameraInput(0, 0, static_cast<float>(y));
}

void AzureRenderApp::keyCallback(
    GLFWwindow* window,
    const int key,
    const int scancode,
    const int action,
    const int modifiers) {
    (void)scancode;
    (void)modifiers;
    auto* application = static_cast<AzureRenderApp*>(
        glfwGetWindowUserPointer(window));
    if (application == nullptr) {
        return;
    }
    auto* game=application->activeGame();auto* runtime=application->activeRuntime();
    const bool escape=key==GLFW_KEY_ESCAPE&&action==GLFW_PRESS;
#if AZURE_WITH_EDITOR
    if (application->editorState_->editorLayer != nullptr) {
        const bool gameOwnsInput=game&&application->gameViewportFocus_;
        if (!application->editorState_->editorLayer->acceptsViewportShortcuts() &&
            !(gameOwnsInput&&(escape||application->editorState_->editorLayer->acceptsGameInput()))) {
            return;
        }
    }
#endif

    bool uiHandled=false;
    if(application->gameUi_){
        uiHandled=application->gameUi_->key(key,action!=GLFW_RELEASE,action==GLFW_REPEAT);
        if(application->gameUi_->wantsKeyboard())return;
    }
    if(game&&escape){application->gameViewportFocus_=false;application->gameCursorPrimed_=false;game->input().setFocused(false);application->frontend_->setCursorCaptured(false);return;}
    if(uiHandled)return;
    if(game && game->input().bound(key)){
#if AZURE_WITH_EDITOR
        if(application->editorState_->editorLayer&&!application->gameViewportFocus_)return;
#endif
        game->input().key(key,action!=GLFW_RELEASE);return;
    }
    if(runtime && game){
#if AZURE_WITH_EDITOR
        if(auto session=application->runOptions_.editorSession;session&&session->playing()) {
            if(action==GLFW_PRESS&&key==GLFW_KEY_P)
                static_cast<void>(session->execute(runtime->state()==azurerender::RuntimeLifecycle::State::Running?azurerender::EditorCommand::Pause:azurerender::EditorCommand::Resume));
            if(action==GLFW_PRESS&&key==GLFW_KEY_O&&runtime->state()==azurerender::RuntimeLifecycle::State::Paused)
                static_cast<void>(session->execute(azurerender::EditorCommand::Step));
            return;
        }
#endif
        if(action==GLFW_PRESS&&key==GLFW_KEY_P){if(runtime->state()==azurerender::RuntimeLifecycle::State::Running)runtime->pause();else if(runtime->state()==azurerender::RuntimeLifecycle::State::Paused)runtime->resume();return;}
        if(action==GLFW_PRESS&&key==GLFW_KEY_O){if(runtime->state()==azurerender::RuntimeLifecycle::State::Paused)runtime->step();return;}
#if AZURE_WITH_EDITOR
        if(application->runOptions_.editorSession && application->runOptions_.editorSession->playing())return;
#endif
    }
    constexpr float kPi = 3.14159265358979323846F;
    constexpr float kFineStep = kPi / 36.0F;
#if AZURE_WITH_EDITOR
    if(auto session=application->runOptions_.editorSession) {
        const auto& settings=session->context().renderSettings();
        if(action==GLFW_PRESS&&key==GLFW_KEY_F12) {
            static_cast<void>(session->execute(azurerender::EditorCommand::Capture));return;
        }
        if(action==GLFW_PRESS&&key==GLFW_KEY_TAB&&session->context().selectedNode()) {
            session->edit("node.select",{{"index",(session->context().selectedNodeIndex()+1)%session->context().scene().nodes.size()}});return;
        }
        if(action==GLFW_PRESS&&key>=GLFW_KEY_F1&&key<=GLFW_KEY_F3) {
            session->edit("render.preset",{{"value",key-GLFW_KEY_F1}});return;
        }
        auto values=nlohmann::json::object();
        if(action==GLFW_PRESS) {
            if(key==GLFW_KEY_F9)values["stylized"]=!settings.stylizedLightingEnabled;
            if(key==GLFW_KEY_F10)values["innerOutline"]=!settings.innerOutlineEnabled;
        }
        if(action==GLFW_PRESS||action==GLFW_REPEAT) {
            if(key==GLFW_KEY_F7)values["styleMaskStrength"]=std::max(settings.styleMaskStrength-.1F,0.F);
            if(key==GLFW_KEY_F8)values["styleMaskStrength"]=std::min(settings.styleMaskStrength+.1F,2.F);
            if(key==GLFW_KEY_F5)values["diffuseBandThreshold"]=std::max(settings.diffuseBandThreshold-.05F,.05F);
            if(key==GLFW_KEY_F6)values["diffuseBandThreshold"]=std::min(settings.diffuseBandThreshold+.05F,.95F);
            if(key==GLFW_KEY_LEFT_BRACKET)values["outline"]=std::max(settings.outline.strength-.05F,0.F);
            if(key==GLFW_KEY_RIGHT_BRACKET)values["outline"]=std::min(settings.outline.strength+.05F,2.F);
            if(key==GLFW_KEY_MINUS)values["exposure"]=std::max(settings.grade.exposureEv-.25F,-8.F);
            if(key==GLFW_KEY_EQUAL)values["exposure"]=std::min(settings.grade.exposureEv+.25F,8.F);
        }
        if(!values.empty()) { session->edit("render.settings",{{"values",values}});return; }
    }
#endif
#if AZURE_WITH_EDITOR
    if(application->editorState_->editorLayer && (key==GLFW_KEY_W||key==GLFW_KEY_E||key==GLFW_KEY_R||key==GLFW_KEY_Q||key==GLFW_KEY_F||key==GLFW_KEY_0))return;
#endif
    if (action == GLFW_PRESS) {
        if (key == GLFW_KEY_SPACE) {
            application->autoRotate_ = !application->autoRotate_;
            azurerender::RuntimeDiagnostics::instance().print(
                "input",
                "Auto rotate: "
                    + std::string(application->autoRotate_ ? "on" : "paused"));
        } else if (key == GLFW_KEY_R) {
            application->autoRotate_ = true;
            application->rotationSpeed_ = 0.65F;
            azurerender::RuntimeDiagnostics::instance().print(
                "input", "Auto rotate: on (standard speed)");
        } else if (key >= GLFW_KEY_1 && key <= GLFW_KEY_4) {
            application->rotationAngle_ =
                kPi * 0.25F
                + static_cast<float>(key - GLFW_KEY_1) * kPi * 0.5F;
            application->cameraPosition_ = {2.8F, 2.1F, 3.2F};
            application->cameraTarget_ = {0.0F, 0.0F, 0.0F};
            application->autoRotate_ = false;
            application->rotationSpeed_ = 0.65F;
            azurerender::RuntimeDiagnostics::instance().print(
                "input",
                "Angle preset: " + std::to_string(key - GLFW_KEY_0));
        } else if (key == GLFW_KEY_5) {
            application->rotationAngle_ = kPi * 0.25F;
            application->cameraPosition_ = {0.915F, 1.507F, 1.046F};
            application->cameraTarget_ = {0.0F, 0.82F, 0.0F};
            application->autoRotate_ = false;
            application->rotationSpeed_ = 0.65F;
            azurerender::RuntimeDiagnostics::instance().print(
                "input", "View preset: 5 (face close-up)");
        } else if (key == GLFW_KEY_6) {
            application->activatePortfolioOrbit();
        } else if (key == GLFW_KEY_7 || key == GLFW_KEY_8
                   || key == GLFW_KEY_9) {
            if (application->sceneRenderer_ != nullptr) {
                application->sceneRenderer_->onAnimationKey(key, action);
            }
        } else if (key == GLFW_KEY_0) {
            application->renderSettings_.diagnosticView =
                (application->renderSettings_.diagnosticView + 1) % 5;
            constexpr std::array<const char*, 5> kDiagnosticNames = {
                "Beauty",
                "World Normal",
                "Internal Outline",
                "Shadow Map",
                "Depth",
            };
            azurerender::RuntimeDiagnostics::instance().print(
                "input",
                std::string("Diagnostic view: ")
                    + kDiagnosticNames[application->renderSettings_.diagnosticView]);
        } else if (key == GLFW_KEY_H) {
            application->hudEnabled_ = !application->hudEnabled_;
            azurerender::RuntimeDiagnostics::instance().print(
                "input",
                "HUD: " + std::string(application->hudEnabled_ ? "on" : "off"));
            if (application->hudEnabled_
                && !application->runOptions_.gpuTimingEnabled) {
                azurerender::RuntimeDiagnostics::instance().print(
                    "input",
                    "HUD GPU pass timing is disabled; restart with "
                    "--hud or --gpu-timing to enable it");
            }
        } else if (key == GLFW_KEY_F12) {
            application->screenshotRequested_ = true;
            azurerender::RuntimeDiagnostics::instance().print(
                "input", "Screenshot requested");
        } else if (key >= GLFW_KEY_F1 && key <= GLFW_KEY_F3) {
            azurerender::applyShowcasePresetLook(
                application->renderSettings_,
                static_cast<std::uint32_t>(key - GLFW_KEY_F1));
            azurerender::RuntimeDiagnostics::instance().print(
                "input",
                "Showcase preset: "
                    + std::to_string(key - GLFW_KEY_F1 + 1) + " ("
                    + std::string(azurerender::showcasePresetName(
                        application->renderSettings_.showcasePreset))
                    + ")");
        } else if (key == GLFW_KEY_F4 || key == GLFW_KEY_F11) {
            if (application->sceneRenderer_ != nullptr) {
                application->sceneRenderer_->onAnimationKey(key, action);
            }
        } else if (key == GLFW_KEY_F10) {
            application->renderSettings_.innerOutlineEnabled =
                !application->renderSettings_.innerOutlineEnabled;
            azurerender::RuntimeDiagnostics::instance().print(
                "input",
                "Inner outlines: "
                    + std::string(
                        application->renderSettings_.innerOutlineEnabled ? "on" : "off"));
        } else if (key == GLFW_KEY_F9) {
            application->renderSettings_.stylizedLightingEnabled =
                !application->renderSettings_.stylizedLightingEnabled;
            azurerender::RuntimeDiagnostics::instance().print(
                "input",
                "Stylized lighting: "
                    + std::string(
                        application->renderSettings_.stylizedLightingEnabled ? "on" : "off"));
        }
    }
    if (action == GLFW_PRESS || action == GLFW_REPEAT) {
        if (key == GLFW_KEY_LEFT) {
            application->rotationAngle_ -= kFineStep;
            application->autoRotate_ = false;
        } else if (key == GLFW_KEY_RIGHT) {
            application->rotationAngle_ += kFineStep;
            application->autoRotate_ = false;
        } else if (key == GLFW_KEY_F7) {
            application->renderSettings_.styleMaskStrength = std::max(
                application->renderSettings_.styleMaskStrength - 0.10F,
                0.0F);
            azurerender::RuntimeDiagnostics::instance().print(
                "input",
                "Style mask strength: "
                    + std::to_string(
                        application->renderSettings_.styleMaskStrength));
        } else if (key == GLFW_KEY_F8) {
            application->renderSettings_.styleMaskStrength = std::min(
                application->renderSettings_.styleMaskStrength + 0.10F,
                2.0F);
            azurerender::RuntimeDiagnostics::instance().print(
                "input",
                "Style mask strength: "
                    + std::to_string(
                        application->renderSettings_.styleMaskStrength));
        } else if (key == GLFW_KEY_F5) {
            application->renderSettings_.diffuseBandThreshold = std::max(
                application->renderSettings_.diffuseBandThreshold - 0.05F,
                0.05F);
            azurerender::RuntimeDiagnostics::instance().print(
                "input",
                "Diffuse band threshold: "
                    + std::to_string(
                        application->renderSettings_.diffuseBandThreshold));
        } else if (key == GLFW_KEY_F6) {
            application->renderSettings_.diffuseBandThreshold = std::min(
                application->renderSettings_.diffuseBandThreshold + 0.05F,
                0.95F);
            azurerender::RuntimeDiagnostics::instance().print(
                "input",
                "Diffuse band threshold: "
                    + std::to_string(
                        application->renderSettings_.diffuseBandThreshold));
        }

    }
}

nlohmann::json AzureRenderApp::observeGameState() {
    auto* game=activeGame();
    if(!game)throw std::logic_error("Game observation requires an active project");
    nlohmann::json state;
    state["frame"]=gameplayFrame_;state["camera"]=cameraPosition_;state["target"]=cameraTarget_;state["focused"]=game->input().focused();
    state["animations"]=nlohmann::json::array();
    if(auto* presentation=activePresentation())for(const auto& animation:presentation->animations()) {
        auto record=animationObservation(animation);
        auto feet=presentation->footPlantObservation(animation.node);
        if (!feet.is_null()) record["footPlant"]=std::move(feet);
        state["animations"].push_back(std::move(record));
    }
    state["characters"]=nlohmann::json::array();
    activeRuntime()->world().each<azurerender::game::Character>([&](auto entity,const auto&){
        const auto* transform=activeRuntime()->world().tryGet<azurerender::ecs::TransformComponent>(entity);
        const auto* animator=activeRuntime()->world().tryGet<azurerender::game::Animator>(entity);
        if(transform)state["characters"].push_back({{"node",activeRuntime()->nodeId(entity)},{"position",transform->translation},
            {"rotation",transform->rotation},{"grounded",game->physics().grounded(entity)},
            {"velocity",game->physics().velocity(entity)},
            {"state",animator?animator->state:""},{"playbackRate",animator?animator->playbackRate:0}});
    });
    auto* runtime=activeRuntime();state["tasks"]=nlohmann::json::array();
    runtime->world().each<azurerender::game::TaskState>([&](auto entity,const auto& task){
        state["tasks"].push_back({{"node",runtime->nodeId(entity)},{"started",task.started},{"collected",task.collected},
            {"doorOpened",task.doorOpened},{"completed",task.completed}});});
    unsigned collectibles=0;bool doorOpen=false,checkpointActivated=false;
    runtime->world().each<azurerender::game::Collectible>([&](auto,const auto& value){if(!value.collected)++collectibles;});
    runtime->world().each<azurerender::game::Door>([&](auto,const auto& value){doorOpen|=value.open;});
    runtime->world().each<azurerender::game::Checkpoint>([&](auto,const auto& value){checkpointActivated|=value.activated;});
    state["collectibles"]=collectibles;state["doorOpen"]=doorOpen;state["checkpointActivated"]=checkpointActivated;
    state["levelRevision"]=runtime->sceneRevision();
    state["rigidBodies"]=nlohmann::json::array();
    runtime->world().each<azurerender::ecs::TransformComponent,azurerender::game::RigidBody>([&](auto entity,const auto& transform,const auto& body){
        if(body.kinematic)state["rigidBodies"].push_back({{"node",runtime->nodeId(entity)},{"position",transform.translation}});
    });
    state["audioStarts"]=activePresentation()?activePresentation()->audioStarts():0;
    state["interactionTarget"]=game->interactionTarget()?game->interactionTarget()->node:std::string();
    state["cameraObstructed"]=game->hasCamera()&&game->camera().actualDistance()<game->camera().distance()-.1F;

    auto* levels=kernel_.levels.get();
#if AZURE_WITH_EDITOR
    if(runOptions_.editorSession)levels=runOptions_.editorSession->levels();
#endif
    state["levelReference"]=levels?levels->currentReference():std::string();
    state["loading"]=levels&&levels->loading();
    state["loadError"]=levels?levels->lastError():std::string();
    state["scriptErrors"]=activeScripts()?activeScripts()->errors():std::vector<std::string>{};
    state["presentationErrors"]=activePresentation()?activePresentation()->errors():std::vector<std::string>{};
    return state;
}
