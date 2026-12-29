#pragma once

#include "editor/plugins/EditorPreview.hpp"
#include "narrative/Stage.hpp"
#include <functional>
#include <map>

namespace azurerender {
class EditorContext;
namespace narrative {

struct ViewFrame {
    SceneViewSample view;
    std::shared_ptr<const Layered2DState> layers;
    std::string camera;
};

class IStageView {
public:
    virtual ~IStageView() = default;
    virtual const IStageAdapter& adapter() const = 0;
    virtual ViewFrame capture(const StageSample&) = 0;
};

class EditorStageBindings final {
public:
    using Layers = std::shared_ptr<const Layered2DScene>;
    using Factory = std::function<std::shared_ptr<IStageView>(
        const EditorContext&,const nlohmann::json&,const Layers&)>;
    void add(const std::string& id, Factory factory);
    std::shared_ptr<IStageView> create(const EditorContext&,const nlohmann::json& config,
                                       const Layers& layers) const;
private:
    std::map<std::string,Factory> factories_;
};

EditorStageBindings standardStageViews();
} // namespace narrative
} // namespace azurerender
