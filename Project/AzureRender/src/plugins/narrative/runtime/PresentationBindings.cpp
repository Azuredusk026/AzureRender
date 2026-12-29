#include "PresentationBindings.hpp"
#include "plugins/narrative/stages/Layered2DStageAdapter.hpp"
#include "plugins/narrative/stages/LayeredStory.hpp"
#include "plugins/narrative/document/StoryDocument.hpp"
#include "plugins/narrative/stages/Scene3DStageAdapter.hpp"
#include "plugins/narrative/stages/OverlaySkin.hpp"
#include "runtime/GameUi.hpp"
#include "runtime/PresentationRuntime.hpp"

namespace azurerender::narrative {
namespace {
using Json = nlohmann::json;

template<class Factories>
const auto& findFactory(const Factories& factories, const std::string& id) {
    const auto factory = factories.find(id);
    if (factory == factories.end()) throw std::invalid_argument("Missing presentation binding " + id);
    return factory->second;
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

std::shared_ptr<const NarrativeProgram> PresentationBindings::Source::compile() const {
    return std::make_shared<const NarrativeProgram>(graph,catalog);
}

void PresentationBindings::addStage(const std::string& id, StageFactory factory) {
    if (!factory) throw std::invalid_argument("Missing stage factory " + id);
    addLoader(id,[factory=std::move(factory)](const Json& config,PresentationFrame& frame,const Source& source) {
        return Binding{source.compile(),factory(config,frame)};
    });
}

void PresentationBindings::addLoader(const std::string& id, Loader loader) {
    if (!gameplay::identifier(id) || !loader || !stages_.emplace(id,std::move(loader)).second)
        throw std::invalid_argument("Invalid or duplicate stage registration " + id);
}

void PresentationBindings::addSkin(const std::string& id, SkinFactory factory) {
    if (!gameplay::identifier(id) || !factory || !skins_.emplace(id,std::move(factory)).second)
        throw std::invalid_argument("Invalid or duplicate skin registration " + id);
}

PresentationBindings::Binding PresentationBindings::stage(const Json& config,PresentationFrame& frame,
                                                            const Source& source) const {
    const auto id=config.at("adapter").get<std::string>();
    auto binding=findFactory(stages_,id)(config,frame,source);
    if (!binding.adapter || !binding.program || !binding.program->playable())
        throw std::logic_error("Invalid stage binding " + id);
    return binding;
}

std::unique_ptr<IPresentationSkin> PresentationBindings::skin(const Json& config,PresentationFrame& frame) const {
    const auto id=config.value("type","overlay");
    auto skin=findFactory(skins_,id)(config,frame);
    if (!skin) throw std::logic_error("Empty skin binding " + id);
    return skin;
}

PresentationBindings standardPresentation() {
    PresentationBindings bindings;
    bindings.addLoader("layered-2d",[](const Json& config,PresentationFrame& frame,
                                        const PresentationBindings::Source& source) {
        auto layers=frame.ui().layers();
        auto reader=story::layeredProgram(source.graph,layers,NarrativeProgram::Mode::Playback);
        PresentationBindings::Binding result;
        Layered2DStageAdapter::Base base;
        if (reader) {
            auto doc=std::make_shared<const story::StoryDocument>(source.graph,reader,source.catalog);
            result.program={doc,doc->projection().program()};
            base=[doc](const std::string& id,double time){ return doc->sample(id,time); };
        } else result.program=source.compile();
        result.adapter=std::make_unique<Layered2DStageAdapter>(config,std::move(layers),
            [&frame]() -> Layered2DState& { return frame.ui().layeredState(); },std::move(base));
        return result;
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
