#include "SceneStagePreview.hpp"
#include "editor/EditorContext.hpp"
#include "plugins/narrative/stages/Layered2DStageAdapter.hpp"
#include "plugins/narrative/stages/Scene3DStageAdapter.hpp"
#include "runtime/ComponentRegistry.hpp"
#include "runtime/RuntimeLifecycle.hpp"
#include "runtime/camera/GameCameraService.hpp"

namespace azurerender::narrative {
namespace {
using Json = nlohmann::json;
using Layers = std::shared_ptr<const Layered2DScene>;

class LayeredView final : public IStageView {
public:
    LayeredView(const Json& config,const Layers& layers) : adapter_(config,layers,state_) {}
    const IStageAdapter& adapter() const override { return adapter_; }
    ViewFrame capture(const StageSample& sample) override {
        adapter_.apply(sample);
        return {{},std::make_shared<const Layered2DState>(state_),{}};
    }
private:
    Layered2DState state_;
    Layered2DStageAdapter adapter_;
};

class SceneView final : public IStageView {
public:
    SceneView(const EditorContext& context,const Json& config) {
        // This world has transforms and camera data only. No game systems,
        // save services, script backends or event consumers are installed.
        runtime_.loadScene(context.scene());
        for (const auto& node : context.scene().nodes) {
            const auto data = context.componentData(node.id,"azure.camera");
            if (!data.is_object()) continue;
            runtimeComponentRegistry().install("azure.camera",runtime_.world(),runtime_.entity(node.id),
                {{"type","azure.camera"},{"version",2},{"data",data}});
        }
        adapter_ = std::make_unique<Scene3DStageAdapter>(config,runtime_);
    }
    const IStageAdapter& adapter() const override { return *adapter_; }
    ViewFrame capture(const StageSample& sample) override {
        adapter_->apply(sample);
        auto scene = std::make_shared<const SceneDocument>(runtime_.snapshotScene());
        const auto camera = resolveGameCamera(runtime_,*scene);
        ViewFrame frame;
        frame.view.scene = std::move(scene);
        if (camera.view) frame.view.camera = std::make_shared<const CameraViewDescriptor>(*camera.view);
        frame.camera = camera.node;
        return frame;
    }
private:
    RuntimeLifecycle runtime_;
    std::unique_ptr<Scene3DStageAdapter> adapter_;
};
} // namespace

void EditorStageBindings::add(const std::string& id, Factory factory) {
    if (!gameplay::identifier(id) || !factory || !factories_.emplace(id,std::move(factory)).second)
        throw std::invalid_argument("Invalid or duplicate preview stage " + id);
}

std::shared_ptr<IStageView> EditorStageBindings::create(const EditorContext& context, const Json& config,
                                                         const Layers& layers) const {
    const auto id = config.at("adapter").get<std::string>();
    const auto it = factories_.find(id);
    if (it==factories_.end()) throw std::invalid_argument("Missing editor stage adapter " + id);
    auto view = it->second(context,config,layers);
    if (!view) throw std::logic_error("Empty stage view " + id);
    return view;
}

EditorStageBindings standardStageViews() {
    EditorStageBindings views;
    views.add("layered-2d",[](const EditorContext&,const Json& root,const Layers& scene) {
        return std::make_shared<LayeredView>(root,scene);
    });
    views.add("scene-3d",[](const EditorContext& editor,const Json& root,const Layers&) {
        return std::make_shared<SceneView>(editor,root);
    });
    return views;
}
} // namespace azurerender::narrative
