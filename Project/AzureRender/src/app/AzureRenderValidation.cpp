#include "AzureRenderApp.hpp"
#include "extensions/ISceneRenderer.hpp"
#include "runtime/LevelRenderSettings.hpp"
#include <cstdlib>
#include <fstream>
void AzureRenderApp::initializeValidation() {
    const bool editorQueries=applicationFrontend_->needsObservations();
    if(runOptions_.validationScript.empty()&&runOptions_.validationTokenEnvironment.empty()&&!editorQueries)return;
    using namespace azurerender;
    auto observations = std::make_unique<ObservationRegistry>();
    observations->add("engine.status",[]{return ObservationValue(std::string("ready"));});
    observations->add("game.state",[this]{return ObservationValue(observeGameState().dump());});
    observations->add("render.residency",[this]{
        const auto& allocation=gpuAllocator_.statistics();
        const auto ui=gameUiRenderer_?gameUiRenderer_->statistics():GameUiGeometryStatistics{};
        return ObservationValue(nlohmann::json{
            {"frame",gameplayFrame_},{"renderer",sceneRenderer_?std::string(sceneRenderer_->name()):std::string()},
            {"activeResourceKey",rendererResourceKey_},{"cachedResourceKey",preparedResourceKey_},
            {"entries",static_cast<unsigned>(!!sceneRenderer_)+static_cast<unsigned>(!!preparedRenderer_)},
            {"cachedReady",preparedRendererReady_},{"cachedLastSubmission",preparedRendererLastSubmission_},
            {"completedSubmission",graphicsCompleted_},{"buffers",allocation.liveBuffers},{"images",allocation.liveImages},
            {"bufferBytes",allocation.liveBufferBytes},{"imageBytes",allocation.liveImageBytes},
            {"uiActiveGeometry",ui.activeGeometry},{"uiRetiredGeometry",ui.retiredGeometry},
            {"uiBuffers",ui.buffers},{"uiBufferBytes",ui.bufferBytes}}.dump());
    });
    observations->add("engine.frameCount",[this]{return ObservationValue(static_cast<std::int64_t>(gameplayFrame_));});
    observations->add("engine.framePacing",[this]{
        return ObservationValue(nlohmann::json{
            {"maximumRate",effectiveFrameRateLimit()},
            {"focused",frontend_->isForeground()},
            {"waitFrames",framePacingWaitFrames_}}.dump());
    });
    observations->add("engine.screenshots",[this]{return ObservationValue(static_cast<std::int64_t>(validationScreenshots_));});
    observations->add("window.displayWakeRequested",[this]{return ObservationValue(frontend_->displayWakeRequested());});
    observations->add("window.surfacePresentation",[this]{
        return ObservationValue(nlohmann::json{
            {"vsync", usesWindowSurface() && effectiveVsync()},
            {"mode", !usesWindowSurface() ? "OFFSCREEN" :
                (selectedPresentMode_ == VK_PRESENT_MODE_MAILBOX_KHR ? "MAILBOX" : "FIFO")}}.dump());
    });
    observations->add("engine.gameInputSource",[this]{return ObservationValue(std::string(gameInputReplay_?"replay":"window"));});
    observations->add("scene.nodeCount",[this]{
        if(auto count=applicationFrontend_->observedNodeCount())return ObservationValue(static_cast<std::int64_t>(*count));
        return ObservationValue(static_cast<std::int64_t>(kernel_.runtime.snapshotScene().nodes.size()));
    });
    const auto settingDescriptors=engineSettings_->describe();
    for(const auto& field:settingDescriptors.items()) {
        const auto name=field.key();
        observations->add("setting."+name,[this,name]{
            const auto value=engineSettings_->get(name);
            if(value.is_boolean())return ObservationValue(value.get<bool>());
            if(value.is_number_integer())return ObservationValue(value.get<std::int64_t>());
            if(value.is_number())return ObservationValue(value.get<double>());
            return ObservationValue(value.get<std::string>());
        });
        observations->add("setting.source."+name,[this,name]{return ObservationValue(std::string(settingSourceName(engineSettings_->source(name))));});
    }
    observations->add("render.exposure",[this]{return ObservationValue(static_cast<double>(effectiveRenderSettings_.grade.exposureEv));});
    observations->add("render.diagnosticView",[this]{return ObservationValue(static_cast<std::int64_t>(effectiveRenderSettings_.diagnosticView));});
    observations->add("render.sampling",[this]{return ObservationValue(nlohmann::json{
        {"quality",effectiveRenderSettings_.antiAliasing},
        {"outputExtent",{renderExtent_.width,renderExtent_.height}},
        {"sceneExtent",{sceneRenderExtent_.width,sceneRenderExtent_.height}}}.dump());});
    ValidationCallbacks callbacks;
    applicationFrontend_->registerObservations(*observations,callbacks);
    callbacks.input=[this](const nlohmann::json& request) {
        const auto& event=request.at("event");
        const auto domain=request.value("domain",std::string(applicationFrontend_->acceptsEditorEvents()?"editor":"game"));
        if(domain=="editor"){
            applicationFrontend_->queueEditorEvent(event);
            return nlohmann::json{{"queued",true},{"domain",domain}};
        }
        if(domain=="game-ui"){
            if(!gameUi_)throw std::logic_error("Game UI input requires an active document");
            if(event.at("action")=="character"){
                if(!gameUi_->wantsKeyboard())throw std::logic_error("Game UI field requires focus");
                const auto value=event.at("value").get<std::int64_t>();
                if(value<0 || value>0x10ffff || (value>=0xd800 && value<=0xdfff))
                    throw std::invalid_argument("Invalid game UI character");
                gameUi_->character(static_cast<char32_t>(value));
                return nlohmann::json{{"domain",domain},{"typed",true}};
            }
            if(event.at("action")=="key"){
                if(!gameUi_->wantsKeyboard())throw std::logic_error("Game UI field requires focus");
                const auto key=event.at("key").get<int>();
                if(!isGameplayKey(key))throw std::invalid_argument("Invalid game UI key");
                gameUi_->key(key,event.at("down").get<bool>());
                return nlohmann::json{{"domain",domain},{"typed",true}};
            }
            if(event.at("action")!="click")throw std::invalid_argument("Unsupported game UI input");
            const auto id=event.at("target").get<std::string>();
            const auto bounds=gameUi_->bounds(id);
            const auto x=bounds[0]+bounds[2]/2, y=bounds[1]+bounds[3]/2;
            if(!(bounds[2]>0 && bounds[3]>0 && x>=0 && y>=0
                && x<static_cast<float>(renderExtent_.width) && y<static_cast<float>(renderExtent_.height)))
                throw std::invalid_argument("Game UI target is outside the viewport");
            const auto pixelX=static_cast<int>(x),pixelY=static_cast<int>(y);
            if(!gameUi_->wantsPointer(pixelX,pixelY))
                throw std::invalid_argument("Game UI target has no pointer interaction");
            gameUi_->pointer(pixelX,pixelY,true);
            gameUi_->pointer(pixelX,pixelY,false);
            return nlohmann::json{{"clicked",id},{"domain",domain}};
        }
        if(domain!="game")throw std::invalid_argument("Unknown input domain");
        if(!activeGame())throw std::logic_error("Input requires an active project");
        if(!gameInputReplay_) {
            GameInputReplay queued;
            if(!runOptions_.gameActionsPath.empty()){std::ifstream file(runOptions_.gameActionsPath);nlohmann::json script;file>>script;queued=GameInputReplay::parse(script);}
            queued.enqueue(event,gameplayFrame_);gameInputReplay_=std::move(queued);
        }else gameInputReplay_->enqueue(event,gameplayFrame_);
        return nlohmann::json{{"queued",true},{"domain",domain}};
    };
    callbacks.capture=[this](const nlohmann::json& request) {
        const auto label=request.value("label",std::string("validation"));
        if(label.empty()||label.size()>128||label.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_")!=std::string::npos)
            throw std::invalid_argument("Screenshot label requires a portable basename");
        pendingScreenshotLabel_=label;screenshotRequested_=true;return nlohmann::json{{"label",label},{"scheduled",true}};
    };
    validation_ = std::make_unique<HostValidationSession>(std::move(observations), std::move(callbacks));
    applicationFrontend_->validationReady();
    if (!runOptions_.validationScript.empty())
        validation_->loadScript(std::filesystem::u8path(runOptions_.validationScript));
    if (!runOptions_.validationTokenEnvironment.empty()) {
        const auto* token = std::getenv(runOptions_.validationTokenEnvironment.c_str());
        validation_->listen(
            ValidationEndpoint{runOptions_.validationAddress, token ? token : "", runOptions_.validationPort},
            std::filesystem::u8path(runOptions_.validationEndpoint));
    }
}
void AzureRenderApp::finishValidation() {
    if(!validation_)return;
    if(!runOptions_.validationReport.empty()) {
        auto report=validation_->report();report["mode"]="production";report["fixedFrameStep"]=runOptions_.fixedFrameStep;
        report["fixedDescriptors"]=runOptions_.bindlessDisabled;report["cpuSkinning"]=runOptions_.computeSkinningDisabled;
        report["renderSettings"]=encodeLevelRenderSettings(effectiveRenderSettings_);
        report["window"]={{"width",swapchainExtent_.width},{"height",swapchainExtent_.height}};
        report["viewport"]={{"width",renderExtent_.width},{"height",renderExtent_.height}};
        std::ofstream file(runOptions_.validationReport);file<<report.dump(2);if(!file)throw std::runtime_error("Cannot write validation report");
    }
    validation_->stop();
    if(!validation_->report().at("passed").get<bool>())throw std::runtime_error("Validation script failed");
}
