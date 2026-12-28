#pragma once
#include "runtime/IScriptRuntime.hpp"
#include "runtime/IScriptWatch.hpp"
#include "runtime/AssetDatabase.hpp"
#include "runtime/GameRuntime.hpp"
#include <functional>
#include <memory>
namespace azurerender {
class ScriptRuntime final:public IScriptRuntime, public IScriptWatch {
public:
    ScriptRuntime(RuntimeLifecycle& runtime, GameRuntime& game, AssetDatabase& assets);
    ~ScriptRuntime() override;
    void initialize() override;
    void fixedStep(double delta) override;
    void dispatch(const PhysicsEvent& event) override;
    void dispatchInteraction(const InteractionTarget& event) override;
    void reloadChanged() override;
    void shutdown() noexcept override;
    void setLevelHandler(std::function<void(std::string)> handler) override;
    void setAudioHandler(std::function<void(ecs::Entity)> handler) override;
    void setAudioTransport(PresentationRuntime& presentation) override;
    void setUiHandler(std::function<void(std::string,std::string)> handler) override;
    std::size_t activeCount() const override;
    const std::vector<std::string>& errors() const override;
    const std::vector<StructuredDiagnostic>& diagnostics() const override;
    ScriptRuntimeCapabilities capabilities() const override {return {"lua",true,false};}
    void setSaveStore(std::shared_ptr<ProjectSaveStore>) override;
    void setMediaService(std::shared_ptr<IMediaLibraryService>) override;
    void setLevelSession(LevelSession&) override;
    void setUiProvider(std::function<GameUi*()>) override;
    bool setPreviewDataset(ScriptDatasetSnapshot) override;
    void enableWatch() override;
    ScriptWatchFrame captureWatch() const override;
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
}
