#pragma once

#include "narrative/Stage.hpp"
#include "runtime/SceneServices.hpp"

namespace azurerender::narrative {

// Services resolve only inside a script call. Adapters keep these providers,
// never a borrowed UI, transport or script environment across frames.
class PresentationFrame final {
public:
    PresentationFrame() = default;
    PresentationFrame(const PresentationFrame&) = delete;
    PresentationFrame& operator=(const PresentationFrame&) = delete;
    class Scope final {
    public:
        Scope(PresentationFrame& owner,const SceneServiceCall& current);
        ~Scope();
        Scope(const Scope&) = delete;
        Scope& operator=(const Scope&) = delete;
    private:
        PresentationFrame& owner_;
    };
    RuntimeLifecycle& runtime() const;
    GameUi& ui() const;
    PresentationRuntime& presentation() const;
private:
    const SceneServiceCall* current_ = nullptr;
};

class PresentationBindings final {
public:
    using Json = nlohmann::json;
    using StageFactory = std::function<std::unique_ptr<IStageAdapter>(const Json&,PresentationFrame&)>;
    using SkinFactory = std::function<std::unique_ptr<IPresentationSkin>(const Json&,PresentationFrame&)>;
    void addStage(const std::string& id, StageFactory);
    void addSkin(const std::string& id, SkinFactory);
    std::unique_ptr<IStageAdapter> stage(const Json& config, PresentationFrame&) const;
    std::unique_ptr<IPresentationSkin> skin(const Json& config, PresentationFrame&) const;
private:
    std::map<std::string,StageFactory> stages_;
    std::map<std::string,SkinFactory> skins_;
};

PresentationBindings standardPresentation();
} // namespace azurerender::narrative
