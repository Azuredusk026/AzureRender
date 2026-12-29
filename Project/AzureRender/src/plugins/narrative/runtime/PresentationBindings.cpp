#include "PresentationBindings.hpp"
#include "plugins/narrative/stages/Layered2DStageAdapter.hpp"
#include "plugins/narrative/stages/Scene3DStageAdapter.hpp"
#include "plugins/narrative/stages/OverlaySkin.hpp"
#include "runtime/GameUi.hpp"
#include "runtime/PresentationRuntime.hpp"

namespace azurerender::narrative {
namespace {
using Json = nlohmann::json;

template<class Factories>
auto construct(const Factories& factories, const std::string& id,
               const Json& config, PresentationFrame& frame) {
    const auto factory = factories.find(id);
    if (factory == factories.end()) throw std::invalid_argument("Missing presentation binding " + id);
    auto instance = factory->second(config,frame);
    if (!instance) throw std::logic_error("Empty presentation binding " + id);
    return instance;
}
} // namespace

PresentationFrame::Scope::Scope(PresentationFrame& owner,const SceneServiceCall& call) : owner_(owner) {
    if (owner.current_) throw std::logic_error("A scene presentation cannot re-enter itself");
    owner.current_ = &call;
}
PresentationFrame::Scope::~Scope() { owner_.current_ = nullptr; }

RuntimeLifecycle& PresentationFrame::runtime() const {
    if (!current_) throw std::logic_error("No active scene");
    return current_->runtime;
}
GameUi& PresentationFrame::ui() const {
    if (!current_ || !current_->ui) throw std::logic_error("No active game UI");
    return *current_->ui;
}
PresentationRuntime& PresentationFrame::presentation() const {
    if (!current_ || !current_->presentation) throw std::logic_error("No active animation transport");
    return *current_->presentation;
}

void PresentationBindings::addStage(const std::string& id, StageFactory factory) {
    if (!gameplay::identifier(id) || !factory || !stages_.emplace(id,std::move(factory)).second)
        throw std::invalid_argument("Invalid or duplicate stage registration " + id);
}

void PresentationBindings::addSkin(const std::string& id, SkinFactory factory) {
    if (!gameplay::identifier(id) || !factory || !skins_.emplace(id,std::move(factory)).second)
        throw std::invalid_argument("Invalid or duplicate skin registration " + id);
}

std::unique_ptr<IStageAdapter> PresentationBindings::stage(const Json& config,PresentationFrame& frame) const {
    return construct(stages_,config.at("adapter").get<std::string>(),config,frame);
}

std::unique_ptr<IPresentationSkin> PresentationBindings::skin(const Json& config,PresentationFrame& frame) const {
    return construct(skins_,config.value("type","overlay"),config,frame);
}

PresentationBindings standardPresentation() {
    PresentationBindings bindings;
    bindings.addStage("layered-2d",[](const Json& config,PresentationFrame& frame) {
        return std::make_unique<Layered2DStageAdapter>(config,frame.ui().layers(),
            [&frame]() -> Layered2DState& { return frame.ui().layeredState(); });
    });
    bindings.addStage("scene-3d",[](const Json& config,PresentationFrame& frame) {
        return std::make_unique<Scene3DStageAdapter>(config,frame.runtime(),
            [&frame](ecs::Entity entity,const std::string& trigger) {
                frame.presentation().setAnimationParameters(entity,{{trigger,true}},"trigger");
            });
    });
    bindings.addSkin("overlay",[](const Json& config,PresentationFrame& frame) {
        return std::make_unique<OverlaySkin>(config,[&frame]() -> GameUi& { return frame.ui(); });
    });
    return bindings;
}

} // namespace azurerender::narrative
