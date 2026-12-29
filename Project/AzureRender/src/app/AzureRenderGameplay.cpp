#include "app/AzureRenderApp.hpp"
#include "app/AzureRenderInternal.hpp"
#include "render/SceneViewPreparation.hpp"
#include "ecs/GameComponents.hpp"
#include "runtime/EngineSettings.hpp"
#include "runtime/GameUiPreview.hpp"
#include "extensions/ISceneRenderer.hpp"
#include "scenes/BuiltinRendererCatalog.hpp"
#include <algorithm>
#include <stdexcept>
#include <utility>

using namespace azurerender::internal;
namespace {
const azurerender::game::WindowPresentation* windowPresentation(azurerender::RuntimeLifecycle* runtime) {
    const auto* windows = runtime ? runtime->world().findComponentArray<azurerender::game::WindowPresentation>() : nullptr;
    return windows && !windows->dense().empty() ? &windows->dense().front() : nullptr;
}
bool hasGlitchCamera(const azurerender::Level& level) {
    return std::any_of(level.components.begin(),level.components.end(),[](const auto& node) {
        return node.second.contains("azure.screen-glitch");
    });
}
}
azurerender::RuntimeServices AzureRenderApp::activeServices(){return applicationFrontend_->runtimeServices(kernel_);}
azurerender::RuntimeLifecycle* AzureRenderApp::activeRuntime(){return activeServices().runtime;}
azurerender::GameRuntime* AzureRenderApp::activeGame(){return activeServices().game;}
azurerender::IScriptRuntime* AzureRenderApp::activeScripts(){return activeServices().scripts;}
azurerender::PresentationRuntime* AzureRenderApp::activePresentation(){return activeServices().presentation;}
azurerender::AssetDatabase* AzureRenderApp::activeAssets(){auto* levels=activeServices().levels;return levels?&levels->assets():nullptr;}
std::unique_ptr<azurerender::RenderViewService> AzureRenderApp::createRoomGlitchView(
    const azurerender::RenderContext& context,const std::string& rendererId,
    azurerender::RenderViewHandle& handle,bool deferLoad) {
    azurerender::RenderViewDescriptor descriptor;
    descriptor.rendererId=rendererId;
    descriptor.extent={512,288};
    descriptor.scene=context.scene;
    descriptor.sceneWorldCoordinates=context.sceneWorldCoordinates;
    descriptor.useFrameScene=true;
    descriptor.settings=*context.renderSettings;
    if (descriptor.settings.pipeline) descriptor.featureIds=descriptor.settings.pipeline->featureIds;
    descriptor.settings.antiAliasing=1;
    descriptor.transfer=azurerender::ViewColorTransfer::Linear;
    VkPhysicalDeviceProperties properties{};
    vkGetPhysicalDeviceProperties(gpu_.info().physicalDevice,&properties);
    glitchVendorId_=properties.vendorID;
    auto base=context;base.preparedMeshes=nullptr;base.renderSettings=nullptr;base.scene={};
    auto views=std::make_unique<azurerender::RenderViewService>(std::move(base),
        [](const auto& id){return azurerender::BuiltinRendererCatalog::createRegistry().create(id);},
        [this]{vkCheck(vkDeviceWaitIdle(gpu_.info().device),"vkDeviceWaitIdle(room glitch camera)");},1,
        [](const auto& id,const auto& features){return azurerender::BuiltinRendererCatalog::createPipeline({id,features});});
    handle=deferLoad?views->createDeferred(descriptor):views->create(descriptor);
    return views;
}
bool AzureRenderApp::preloadRoomGlitchView(const azurerender::Level& level,double budgetMs) {
    if(!hasGlitchCamera(level))return true;
    const auto key=std::make_pair(level.resourceKey,level.reloadKey());
    if(preparedGlitchKey_!=key)releasePreparedGlitchView();
    try{
        if(!preparedGlitchViews_){
            azurerender::RenderContext context;buildRenderContext(context);
            context.scene=level.scene.renderDescription();context.sceneWorldCoordinates=true;
            const auto settings=azurerender::resolveRenderSettings(*engineSettings_,level.scene.renderSettings);
            context.renderSettings=&settings;
            preparedGlitchViews_=createRoomGlitchView(context,
                azurerender::BuiltinRendererCatalog::documentRendererId(level.scene.renderSettings,!context.scene.resources.empty()),
                preparedGlitchView_,true);
            preparedGlitchKey_=key;
        }
        auto* preparation = preparedResourceKey_ == level.resourceKey ? preparedSceneViews_.get() : nullptr;
        return preparedGlitchViews_->prepare(preparedGlitchView_, &level.preparedMeshes, budgetMs, false, preparation);
    }catch(...){releasePreparedGlitchView();throw;}
}
bool AzureRenderApp::preloadLevelRenderer(const azurerender::Level& level,bool allowActiveReuse){
    const auto requestedAA = engineSettings_->source("render.antiAliasing") == azurerender::SettingSource::Default
        ? level.scene.renderSettings.antiAliasing : engineSettings_->get("render.antiAliasing").get<unsigned>();
    const bool wantsSamples = requestedAA == 4;
    if(allowActiveReuse && wantsSamples == multisampleRequested_ && rendererResourceKey_==level.resourceKey && renderSettings_.pipeline==level.scene.renderSettings.pipeline && renderSettings_.sceneType==level.scene.renderSettings.sceneType && sceneRenderer_ && sceneRenderer_->name()==azurerender::BuiltinRendererCatalog::documentRendererId(level.scene.renderSettings,!level.scene.resources.empty())){
        return preloadRoomGlitchView(level,4.0);
    }
    azurerender::RenderContext context;buildRenderContext(context);context.scene=level.scene.renderDescription();context.preparedMeshes=&level.preparedMeshes;
    if(!preparedRenderer_ || (preparedRenderSettings_.antiAliasing == 4) != wantsSamples || preparedResourceKey_!=level.resourceKey || preparedRenderSettings_.sceneType!=level.scene.renderSettings.sceneType || preparedRenderSettings_.pipeline!=level.scene.renderSettings.pipeline){
        releasePreparedRenderer();
        preparedRenderer_=azurerender::BuiltinRendererCatalog::createDocumentPipeline(level.scene.renderSettings,azurerender::BuiltinRendererCatalog::documentRendererId(level.scene.renderSettings,!context.scene.resources.empty()));
        preparedRenderSettings_=azurerender::resolveRenderSettings(*engineSettings_,level.scene.renderSettings);preparedResourceKey_=level.resourceKey;preparedRendererReady_=false;
        if (hasGlitchCamera(level))
            preparedSceneViews_ = std::make_shared<azurerender::SceneViewPreparation>();
    }
    if(!preparedRendererReady_){
        context.renderSettings=&preparedRenderSettings_;
        prepareSceneSamples(context, *preparedRenderer_);
        context.sceneViewPreparation = preparedSceneViews_.get();
        try{preparedRendererReady_=preparedRenderer_->prepareLoad(context,4.0);}
        catch(...){releasePreparedRenderer();throw;}
    }
    if (!preparedRendererReady_ || !preloadRoomGlitchView(level, 4.0)) return false;
    preparedSceneViews_.reset();
    return true;
}
void AzureRenderApp::prepareLevelRenderer(const azurerender::Level& level){
    const auto publishGlitch=[&] {
        const bool camera=hasGlitchCamera(level);
        if(camera)while(!preloadRoomGlitchView(level,4.0)){}
        clearRoomGlitch();
        if(camera){
            roomGlitchViews_=std::move(preparedGlitchViews_);
            roomGlitchView_=std::exchange(preparedGlitchView_,0);
            preparedGlitchKey_={};
        }
    };
    applicationFrontend_->invalidateAssetPreviews();
    azurerender::RenderContext context;buildRenderContext(context);context.scene=level.scene.renderDescription();
    auto targetSettings=azurerender::resolveRenderSettings(*engineSettings_,level.scene.renderSettings);context.renderSettings=&targetSettings;
    const bool wantsSamples = targetSettings.antiAliasing == 4;
    if(wantsSamples == multisampleRequested_ && rendererResourceKey_==level.resourceKey && renderSettings_.pipeline==level.scene.renderSettings.pipeline && sceneRenderer_ && sceneRenderer_->name()==azurerender::BuiltinRendererCatalog::documentRendererId(level.scene.renderSettings,!context.scene.resources.empty()) && sceneRenderer_->reuseScene(context)){
        publishGlitch();
        renderSettings_=level.scene.renderSettings;return;
    }
    if((preparedRenderSettings_.antiAliasing == 4) != wantsSamples || preparedResourceKey_!=level.resourceKey || !preparedRendererReady_ || preparedRenderSettings_.pipeline!=level.scene.renderSettings.pipeline || preparedRenderSettings_.sceneType!=level.scene.renderSettings.sceneType){
        // A rejected active instance cannot satisfy the fallback preparation.
        const auto start = runOptions_.gpuTimingEnabled ? std::chrono::steady_clock::now()
                                                       : std::chrono::steady_clock::time_point{};
        while(!preloadLevelRenderer(level,false)){}
        if (runOptions_.gpuTimingEnabled)
            submissionCounters_.rendererFallbackMs = std::chrono::duration<double, std::milli>(
                std::chrono::steady_clock::now() - start).count();
    }
    // The previous scene remains cached. Only reusing a renderer with work
    // still in flight needs GPU retirement; ordinary alternating loads reuse
    // a renderer whose last submission completed many frames earlier.
    if(preparedRendererLastSubmission_>frameExecution_.completed() ||
        (screenBlackout_ && frameExecution_.submitted()>frameExecution_.completed())){
        vkCheck(vkDeviceWaitIdle(gpu_.info().device),"vkDeviceWaitIdle(renderer reuse)");
        frameExecution_.retireAll();
        drainGpuTimings();
    }
    publishGlitch();
    screenBlackout_.reset();
    prepareSceneSamples(context, *preparedRenderer_);
    static_cast<void>(preparedRenderer_->reuseScene(context));
    sceneRenderer_.swap(preparedRenderer_);
    publishSceneSamples(context);
    preparedResourceKey_=rendererResourceKey_;rendererResourceKey_=level.resourceKey;
    preparedRenderSettings_=renderSettings_;
    preparedRenderSettings_.antiAliasing=effectiveRenderSettings_.antiAliasing;
    renderSettings_=level.scene.renderSettings;
    preparedRendererReady_=static_cast<bool>(preparedRenderer_);
    preparedRendererLastSubmission_=frameExecution_.submitted();
}
void AzureRenderApp::releasePreparedRenderer(){
    releasePreparedGlitchView();
    if(preparedRenderer_){
        if(preparedRendererLastSubmission_>frameExecution_.completed()){
            vkCheck(vkDeviceWaitIdle(gpu_.info().device),"vkDeviceWaitIdle(renderer eviction)");
            frameExecution_.retireAll();
            drainGpuTimings();
        }
        azurerender::RenderContext context;buildRenderContext(context);
        preparedRenderer_->onUnload(context);preparedRenderer_.reset();
    }
    preparedResourceKey_.clear();preparedRendererReady_=false;preparedRendererLastSubmission_=0;
    preparedSceneViews_.reset();
}
void AzureRenderApp::releasePreparedGlitchView(){
    preparedGlitchViews_.reset();
    preparedGlitchView_=0;
    preparedGlitchKey_={};
}
unsigned AzureRenderApp::effectiveFrameRateLimit() {
    constexpr auto key = "runtime.maxFrameRate";
    if (!captureReplay_.sequence() && engineSettings_->source(key) == azurerender::SettingSource::Default) {
        if (const auto* window = windowPresentation(activeRuntime())) {
            if (effectiveVsync()) return 0;
            const auto rate = frontend_->isForeground() ? window->activeFrameRate : window->inactiveFrameRate;
            return std::clamp(rate, 10U, 250U);
        }
    }
    return engineSettings_->get(key).get<unsigned>();
}
bool AzureRenderApp::effectiveVsync() {
    constexpr auto key = "runtime.vsync";
    if (!captureReplay_.sequence() && engineSettings_->source(key) == azurerender::SettingSource::Default) {
        if (const auto* window = windowPresentation(activeRuntime())) return window->vsync;
    }
    return engineSettings_->get(key).get<bool>();
}
void AzureRenderApp::synchronizeGameUi(){
    if (!captureReplay_.sequence()) {
        constexpr auto menuAction = "display-topmost-menu";
        auto* game = activeGame();
        if (game && game->takePlayerExitRequest() && !applicationFrontend_->supportsEditorUi())
            frontend_->requestClose();
        bool menuEnabled = false;
        bool keepDisplayAwake = false;
        std::string_view menuCaption;
        if (auto* runtime = activeRuntime()) {
            auto& world = runtime->world();
            const auto* windows = world.findComponentArray<azurerender::game::WindowPresentation>();
            if (windows && !windows->dense().empty()) {
                auto& state = *world.tryGet<azurerender::game::WindowPresentation>(windows->entities().front());
                if (state.pending) {
                    frontend_->applyWindowPresentation(static_cast<azurerender::WindowMode>(state.mode),
                        static_cast<azurerender::WindowResolution>(state.resolution), state.alwaysOnTop);
                    state.pending = false;
                }
                const auto applied = frontend_->windowPresentation();
                state.mode = static_cast<std::uint32_t>(applied.mode);
                state.resolution = static_cast<std::uint32_t>(applied.resolution);
                state.alwaysOnTop = applied.alwaysOnTop;
                menuEnabled = game && game->input().hasAction(menuAction);
                menuCaption = state.menuCaption;
                keepDisplayAwake = state.screenSleepMode == 1;
            }
        }
        frontend_->setTopmostMenu(menuEnabled, menuCaption);
        if (menuEnabled && frontend_->consumeTopmostMenuToggle()) game->input().activate(menuAction);
        frontend_->setDisplayAwake(keepDisplayAwake);
        if (frontend_->updatePresentationSync(effectiveVsync())) framebufferResized_ = true;
    }
    auto* presentation=activePresentation();auto* assets=activeAssets();const auto reference=presentation?presentation->uiDocument():std::string();
    const auto* active = activeRuntime();
    auto* preview = !active && reference.empty() && layeredPreview_ && !layeredPreview_->ui.empty()
        ? applicationFrontend_->uiPreview() : nullptr;
    const auto path=preview ? layeredPreviewPath_.generic_u8string() :
        (assets&&!reference.empty()?assets->resolveReference(reference).generic_u8string():std::string());
    const auto revision = preview ? preview->revision() : (active ? active->sceneRevision() : 0);
    // A different level may mount the same path. Rebind its UI once so the
    // previous level's poses, post overrides and DOM do not cross the boundary.
    const bool mount = path != gameUiPath_ || (gameUi_ && (gameUi_->isPreview()!=bool(preview) ||
        (preview && gameUi_->layers()!=layeredPreview_) || (gameUi_->layers() && layeredUiRevision_!=revision)));
    if (mount) {
        gameUi_.reset();gameUiPath_.clear();
        if(!path.empty()){
            if(!gameUiRenderer_)gameUiRenderer_=std::make_unique<azurerender::GameUiRenderer>(
                *rhi_,postProcessRenderPass_,resourceLocator_.shaderDirectory(),
                [this](const std::string& source) {
                    auto* current=activeAssets();
                    if(!current)throw std::runtime_error("Game UI has no active asset database");
                    return current->resolveReference(source);
                });
            try {
                gameUi_=std::make_unique<azurerender::GameUi>(std::filesystem::u8path(path),
                    resourceLocator_.publicAsset("fonts/LatoLatin-Regular.ttf"),*gameUiRenderer_,
                    preview ? layeredPreview_ : nullptr);
            } catch (const std::exception& error) {
                if (!preview) throw;
                preview->failed(error.what());
                applicationFrontend_->bindGameUi(nullptr);
                return;
            }
            if (const auto* game = activeGame()) {
                const auto stamp = game->localDateTime();
                gameUi_->initializeText({
                    {"local-date", stamp.substr(0, 4) + "/" + stamp.substr(4, 2) + "/" + stamp.substr(6, 2)},
                    {"local-time", stamp.substr(8, 2) + ":" + stamp.substr(10, 2)}
                });
            }
            gameUiPath_=path;
            layeredUiRevision_ = revision;
            gameUi_->setActionHandler([this](std::string action){
                auto* runtime=activeRuntime();if(!runtime)return;
                if(action=="pause"){
                    if(runtime->state()==azurerender::RuntimeLifecycle::State::Running)runtime->pause();
                    else if(runtime->state()==azurerender::RuntimeLifecycle::State::Paused)runtime->resume();
                }else if(action=="restart"){
                    auto* levels=activeServices().levels;
                    if(levels){levels->request(levels->currentReference());
                        if(runtime->state()==azurerender::RuntimeLifecycle::State::Paused)runtime->resume();}
                }else if(action=="player-exit"){
                    if(!applicationFrontend_->supportsEditorUi())frontend_->requestClose();
                }else if(auto* game=activeGame()){
                    if(action.rfind("ui-region:", 0) == 0 && gameUi_){
                        for (const auto& row : gameUi_->layeredState().regions) {
                            if (row.id == action.substr(10)) {
                                game->input().activateRegion(row.id);
                                break;
                            }
                        }
                    }else game->input().activate(action);
                }
            });
        }
    }
    if(auto* scripts=activeScripts()){
        scripts->setUiHandler([this](std::string id,std::string text){if(gameUi_)gameUi_->setText(id,text);});
        scripts->setUiProvider([this]{return gameUi_.get();});
    }
    if (preview && gameUi_) {
        try { preview->apply(*gameUi_,mount); }
        catch (const std::exception& error) {
            preview->failed(error.what());
            gameUi_.reset();
            gameUiPath_.clear();
        }
    }
    applicationFrontend_->bindGameUi(gameUi_.get());
}
void AzureRenderApp::updateGameUi(double delta){
    synchronizeGameUi();
    if(auto* presentation=activePresentation()){
        animationFrames_+=presentation->animations().size();audioStarts_=std::max(audioStarts_,presentation->audioStarts());
        for(const auto& error:presentation->errors())if(std::find(presentationErrors_.begin(),presentationErrors_.end(),error)==presentationErrors_.end())presentationErrors_.push_back(error);
    }
    // Continue the retirement window when a level unmounts its final UI.
    if (gameUiRenderer_) gameUiRenderer_->beginFrame(++uiSerial_,renderExtent_);
    if(!gameUi_)return;
    gameUi_->resize(static_cast<int>(renderExtent_.width), static_cast<int>(renderExtent_.height),
                    runOptions_.gameUiScale.value_or(frontend_->contentScale()));
    if(!applicationFrontend_->hasDocumentSession())
    {
        // Replayed button edges go through the same per-frame scaling and
        // RmlUi ownership checks as the native window's pointer state.
        const auto pointer = replayPointer_ ? *replayPointer_ : frontend_->pointerState();
        if (replayPointer_ && !pointer.leftDown) replayPointer_.reset();
        gameUi_->pointer(
            static_cast<int>(pointer.x * renderExtent_.width / std::max(pointer.width, 1)),
            static_cast<int>(pointer.y * renderExtent_.height / std::max(pointer.height, 1)),
            pointer.leftDown);
    }
    gameUi_->update(delta);gameUi_->render();
}
