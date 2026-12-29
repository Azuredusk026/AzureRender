#include "AzureRenderApp.hpp"
#include "extensions/ISceneRenderer.hpp"
#include "runtime/LevelRenderSettings.hpp"
#include <cstdlib>
#include "runtime/GameplayKeys.hpp"
#include "runtime/PresentationRuntime.hpp"
#include "ecs/AudioMix.hpp"
#include "ecs/GameComponents.hpp"
#include "validation/ValidationTransport.hpp"
void AzureRenderApp::initializeValidation() {
    const bool editorQueries=applicationFrontend_->needsObservations();
    if(runOptions_.validationScript.empty()&&runOptions_.validationTokenEnvironment.empty()&&!editorQueries)return;
    using namespace azurerender;
    auto observations = std::make_unique<ObservationRegistry>();
    observations->add("game.state",[this]{return ObservationValue(observeGameState().dump());});
    observations->add("game.audioMix",[this]{
        auto* runtime = activeRuntime();
        const auto* presentation = activePresentation();
        if (!runtime || !activeGame() || !presentation)
            throw std::logic_error("Audio observation requires an active project");
        nlohmann::json result = nlohmann::json::object();
        const auto& world = runtime->world();
        const auto* sources = world.findComponentArray<game::AudioSource>();
        if (sources) {
            for (const auto entity : sources->entities()) {
                const auto& source = *sources->tryGet(entity);
                const auto* mix = world.tryGet<game::AudioMix>(entity);
                result[runtime->nodeId(entity)] = {{"volume",source.volume},
                    {"master",mix ? mix->master : 1.0F},{"gain",mix ? mix->gain : 1.0F},
                    {"muted",mix && mix->muted},{"enabled",source.enabled},
                    {"target",game::outputVolume(source.volume,mix)},{"playing",presentation->playing(entity)},
                    {"position",presentation->audioPosition(entity)}};
            }
        }
        return ObservationValue(result.dump());
    });
    observations->add("game.levelRevision",[this]{
        const auto* runtime=activeRuntime();
        if(!runtime || !activeGame())throw std::logic_error("Level observation requires an active project");
        return ObservationValue(static_cast<std::int64_t>(runtime->sceneRevision()));
    });
    observations->add("game.calendar",[this]{
        const auto* game=activeGame();
        if(!game)throw std::logic_error("Calendar observation requires an active project");
        return ObservationValue(nlohmann::json{{"localDateTime",game->localDateTime()},
                                               {"pinned",game->localDateTimePinned()}}.dump());
    });
    observations->add("render.residency",[this]{
        const auto& allocation=gpu_.allocator().statistics();
        const auto ui=gameUiRenderer_?gameUiRenderer_->statistics():GameUiGeometryStatistics{};
        return ObservationValue(nlohmann::json{
            {"frame",gameplayFrame_},{"renderer",sceneRenderer_?std::string(sceneRenderer_->name()):std::string()},
            {"activeResourceKey",rendererResourceKey_},{"cachedResourceKey",preparedResourceKey_},
            {"entries",static_cast<unsigned>(!!sceneRenderer_)+static_cast<unsigned>(!!preparedRenderer_)},
            {"cachedReady",preparedRendererReady_},{"cachedLastSubmission",preparedRendererLastSubmission_},
            {"completedSubmission",frameExecution_.completed()},{"buffers",allocation.liveBuffers},{"images",allocation.liveImages},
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
    observations->add("window.displayWakeRequested",[this]{return ObservationValue(frontend_->displayWakeRequested());});
    observations->add("window.surfacePresentation",[this]{
        return ObservationValue(nlohmann::json{
            {"vsync", gpu_.usesWindowSurface() && effectiveVsync()},
            {"mode", !gpu_.usesWindowSurface() ? "OFFSCREEN" :
                (gpu_.output().presentMode == VK_PRESENT_MODE_MAILBOX_KHR ? "MAILBOX" : "FIFO")}}.dump());
    });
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
    observations->add("render.layered2d", [this] {
        // Validation pumps before the next draw. Report the state that produced
        // the previous readback, without driving the document or the script.
        const auto scene = gameUi_ ? gameUi_->layers() : layeredPreview_;
        const auto* state = gameUi_ ? &gameUi_->layeredState() : layeredPreviewSample_.get();
        const auto& settings = effectiveRenderSettings_;
        nlohmann::json result = {{"frame", gameplayFrame_}, {"view", settings.layered.view},
            {"active", scene && settings.layered.view != 6 && !settings.diagnosticView},
            {"source", !scene ? "none" : gameUi_ && !gameUi_->isPreview() ? "runtime" : "preview"}};
        if (gameUi_ && gameUi_->isPreview()) result["uiPreview"]=true;
        if (scene && state) {
            result["camera"] = state->camera;
            result["meshEnabled"] = state->meshEnabled;
            result["particlesEnabled"] = state->particlesEnabled;
            result["motion"] = state->motion;
            result["deform"] = state->deform;
            result["particleOpacity"] = state->particleOpacity;
            result["regions"] = nlohmann::json::array();
            if (gameUi_) {
                for (const auto& row : state->regions) {
                    result["regions"].push_back({{"id", row.id}, {"layer", row.layer}, {"rect", row.rect},
                        {"bounds", gameUi_->bounds("azure-region-" + row.id)}});
                }
            }
            if (state->transition) {
                const auto& fx = *state->transition;
                result["transition"] = {
                    {"kind", std::string(Layered2DTransition::names.at(static_cast<unsigned>(fx.mode)))},
                    {"progress", fx.progress}, {"amount", fx.amount}, {"rule", fx.rule}, {"softness", fx.softness},
                    {"originSeconds", fx.outgoing->seconds.value_or(0.F)}, {"originCamera", fx.outgoing->camera}};
            }
            if (state->seconds) result["seconds"] = *state->seconds;
            auto& poses = result["poses"] = nlohmann::json::object();
            for (const auto& [name, pose] : state->poses)
                poses[name] = {{"offset", pose.offset}, {"scale", pose.scale},
                               {"opacity", pose.opacity}, {"variant", pose.variant}};
            auto& lights = result["lights"] = nlohmann::json::array();
            for (unsigned i = 0; i < scene->lights.size(); ++i) {
                const auto it = state->lightVectors.find(i);
                lights.push_back(it == state->lightVectors.end() ? scene->lights[i].vector : it->second);
            }
            result["layeredLight"] = settings.layered.light;
            result["post"] = {{"bloomLevels", bloomAppliedLevels_}, {"bloomStrength", settings.bloom.strength},
                {"lut", settings.grade.lut.asset}, {"lutDimension", displayBindings_ && displayBindings_->ready() ? displayBindings_->lut().dimension() : 0},
                {"lutContribution", settings.grade.lutContribution}, {"lensRain", settings.lens.rain},
                {"lensRipple", settings.lens.ripple}, {"lensRadius", settings.lens.radius},
                {"lensWeatherFirst", settings.lens.weatherFirst}};
        }
        return ObservationValue(result.dump());
    });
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
        if(domain=="game-calendar"){
            auto* game=activeGame();
            if(!game || runOptions_.editorMode || !runOptions_.headless || !runOptions_.fixedFrameStep ||
               runOptions_.validationScript.empty() || !runOptions_.validationTokenEnvironment.empty())
                throw std::logic_error("Calendar input requires an offline fixed-step Player replay");
            if(event.size()==2 && event.at("action")=="pin")
                game->pinLocalDateTime(event.at("localDateTime").get<std::string>());
            else if(event.size()==1 && event.at("action")=="system")game->useSystemDateTime();
            else throw std::invalid_argument("Invalid game calendar input");
            return nlohmann::json{{"domain",domain},{"pinned",game->localDateTimePinned()}};
        }
        if(domain=="game-ui"){
            if(!gameUi_)throw std::logic_error("Game UI input requires an active document");
            if(event.at("action")=="pointer"){
                if (applicationFrontend_->hasDocumentSession() || runOptions_.validationScript.empty() ||
                    !runOptions_.validationTokenEnvironment.empty() || !runOptions_.fixedFrameStep)
                    throw std::logic_error("Pointer replay requires a fixed-step Player script");
                if (event.size() != 4 || !event.at("down").is_boolean() ||
                    !event.at("x").is_number_integer() || !event.at("y").is_number_integer() ||
                    event.at("x") < 0 || event.at("x") >= renderExtent_.width ||
                    event.at("y") < 0 || event.at("y") >= renderExtent_.height)
                    throw std::invalid_argument("Expected an in-bounds game UI pointer coordinate");
                const int x = event.at("x").get<int>(), y = event.at("y").get<int>();
                const bool down = event.at("down").get<bool>();
                replayPointer_ = HostPointerState{static_cast<double>(x), static_cast<double>(y),
                    static_cast<int>(renderExtent_.width), static_cast<int>(renderExtent_.height), true, down, false};
                return nlohmann::json{{"domain",domain},{"x",x},{"y",y},{"down",down},
                    {"owned",gameUi_->wantsPointer(x,y)}};
            }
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
            if(event.at("action")=="scroll-into-view"){
                const auto id=event.at("target").get<std::string>();
                if(!gameUi_->scrollIntoView(id))throw std::invalid_argument("Game UI target cannot be scrolled into view");
                return nlohmann::json{{"domain",domain},{"target",id},{"bounds",gameUi_->bounds(id)}};
            }
            if(event.at("action")!="click")throw std::invalid_argument("Unsupported game UI input");
            const auto id=event.at("target").get<std::string>();
            const auto bounds=gameUi_->bounds(id);
            const auto x=bounds[0]+bounds[2]/2, y=bounds[1]+bounds[3]/2;
            if(!(bounds[2]>0 && bounds[3]>0 && x>=0 && y>=0
                && x<static_cast<float>(renderExtent_.width) && y<static_cast<float>(renderExtent_.height)))
                throw std::invalid_argument("Game UI target is outside the viewport");
            const auto pixelX=static_cast<int>(x),pixelY=static_cast<int>(y);
            if(!gameUi_->clickTarget(id,pixelX,pixelY))
                throw std::invalid_argument("Game UI target has no pointer interaction");
            return nlohmann::json{{"clicked",id},{"domain",domain}};
        }
        if(domain!="game")throw std::invalid_argument("Unknown input domain");
        if(!activeGame())throw std::logic_error("Input requires an active project");
        captureReplay_.enqueue(event, gameplayFrame_);
        return nlohmann::json{{"queued",true},{"domain",domain}};
    };
    captureReplay_.registerProbes(std::move(observations), std::move(callbacks));
    applicationFrontend_->validationReady();
    if (!runOptions_.validationScript.empty())
        captureReplay_.loadScript(std::filesystem::u8path(runOptions_.validationScript));
    if (!runOptions_.validationTokenEnvironment.empty()) {
        const auto* token = std::getenv(runOptions_.validationTokenEnvironment.c_str());
        captureReplay_.listen(
            ValidationEndpoint{runOptions_.validationAddress, token ? token : "", runOptions_.validationPort},
            std::filesystem::u8path(runOptions_.validationEndpoint));
    }
}
void AzureRenderApp::finishValidation() {
    if (!captureReplay_.hasProbes()) return;
    nlohmann::json metadata = nlohmann::json::object();
    if (!runOptions_.validationReport.empty()) {
        metadata["mode"] = "production";
        metadata["fixedFrameStep"] = runOptions_.fixedFrameStep;
        metadata["fixedDescriptors"] = runOptions_.bindlessDisabled;
        metadata["cpuSkinning"] = runOptions_.computeSkinningDisabled;
        metadata["renderSettings"] = encodeLevelRenderSettings(effectiveRenderSettings_);
        metadata["window"] = {{"width", gpu_.output().extent.width}, {"height", gpu_.output().extent.height}};
        metadata["viewport"] = {{"width", renderExtent_.width}, {"height", renderExtent_.height}};
    }
    captureReplay_.finishProbes(std::filesystem::u8path(runOptions_.validationReport), metadata);
}
