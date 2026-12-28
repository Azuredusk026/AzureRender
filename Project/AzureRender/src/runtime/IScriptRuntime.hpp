#pragma once
#include "ecs/Entity.hpp"
#include "diagnostics/StructuredDiagnostic.hpp"
#include <functional>
#include <memory>
#include <string>
#include <vector>
namespace azurerender {
struct PhysicsEvent;
struct InteractionTarget;
class ProjectSaveStore;
class IMediaLibraryService;
class LevelSession;
class GameUi;
class PresentationRuntime;
struct ScriptRuntimeCapabilities {
    std::string backend;
    bool hotReload=false;
    bool trustedCompiledExtension=false;
};
// Host-owned, immutable data for a single runtime. A snapshot cannot supply
// executable script source or change a project's library declarations.
struct ScriptDatasetSnapshot {
    struct Module { std::string reference, bytes; };
    std::string reference;
    std::string bytes;
    // Only modules declared by the same mounted table, in manifest order.
    std::vector<Module> modules;
};
class IScriptRuntime {
public:
    virtual ~IScriptRuntime()=default;
    virtual void initialize()=0;
    virtual void fixedStep(double delta)=0;
    void update(double delta) {fixedStep(delta);}
    virtual void dispatch(const PhysicsEvent&)=0;
    virtual void dispatchInteraction(const InteractionTarget&)=0;
    virtual void reloadChanged()=0;
    virtual void shutdown() noexcept=0;
    virtual void setLevelHandler(std::function<void(std::string)>)=0;
    virtual void setAudioHandler(std::function<void(ecs::Entity)>)=0;
    virtual void setUiHandler(std::function<void(std::string,std::string)>)=0;
    virtual std::size_t activeCount() const=0;
    virtual const std::vector<std::string>& errors() const=0;
    virtual const std::vector<StructuredDiagnostic>& diagnostics() const {static const std::vector<StructuredDiagnostic> empty;return empty;}
    virtual ScriptRuntimeCapabilities capabilities() const=0;
    virtual void setSaveStore(std::shared_ptr<ProjectSaveStore>)=0;
    virtual void setMediaService(std::shared_ptr<IMediaLibraryService>)=0;
    virtual void setLevelSession(LevelSession&)=0;
    virtual void setUiProvider(std::function<GameUi*()>)=0;
    virtual void setAudioTransport(PresentationRuntime&)=0;
    // Optional backend capability. Install once, before the first update or reload.
    virtual bool setPreviewDataset(ScriptDatasetSnapshot) { return false; }
};
}
