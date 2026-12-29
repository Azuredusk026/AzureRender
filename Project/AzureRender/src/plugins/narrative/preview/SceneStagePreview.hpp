#pragma once

#include "editor/plugins/EditorPreview.hpp"
#include "narrative/Stage.hpp"
#include "plugins/narrative/document/StoryStage.hpp"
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
    // The document can change on each drag sample. Never retain this borrow.
    virtual ViewFrame capture(const StageSample&,const story::StoryDocument&) = 0;
};

class EditorStageBindings final {
public:
    using Layers = std::shared_ptr<const Layered2DScene>;
    using Factory = std::function<std::shared_ptr<IStageView>(
        const EditorContext&,const nlohmann::json&,const Layers&)>;
    // A source reader may run on a reload worker. Only immutable records and
    // a layer snapshot are in scope. View factories run on the editor thread.
    using Reader = story::StoryStage (*)(const nlohmann::json&,Layers,NarrativeProgram::Mode);
    void add(const std::string& id, Factory factory, Reader reader = nullptr);
    class Readers final {
    public:
        story::StoryStage projection(const nlohmann::json& config,const nlohmann::json& graph,
                                     const Layers&) const;
    private:
        friend class EditorStageBindings;
        std::map<std::string,Reader> entries_;
    };
    Readers readers() const;
    std::shared_ptr<IStageView> create(const EditorContext&,const nlohmann::json& config,
                                       const Layers& layers) const;
private:
    struct Entry { Factory factory; Reader reader; };
    std::map<std::string,Entry> factories_;
    const Entry& find(const nlohmann::json& config) const;
};

EditorStageBindings standardStageViews();
} // namespace narrative
} // namespace azurerender
