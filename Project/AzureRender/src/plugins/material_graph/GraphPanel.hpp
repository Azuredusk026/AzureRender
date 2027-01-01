#pragma once
#include "GraphDocument.hpp"
#include "GraphLabels.hpp"
#include "ViewportTools.hpp"
#include "editor/EditorSession.hpp"
#include "ui/NodeGraphCanvas.hpp"
#include "ui/Widgets.hpp"

namespace azurerender::material_graph {
class GraphPanel final : public IEditorPanel {
public:
    GraphPanel(EditorSession& session,CameraPreview& cameras,PreviewTextures& textures)
        : session_(session), cameras_(cameras), textures_(textures) {}
    std::string_view id() const noexcept override { return "material-graph"; }
    std::string_view title() const noexcept override { return "Shader Graph"; }
    void draw(PanelContext&) override;
private:
    EditorSession& session_;
    CameraPreview& cameras_;
    PreviewTextures& textures_;
    ui::NodeGraphCanvasState canvas_;
    std::string document_, reference_, error_, slot_, slotName_, owner_, nodeFilter_;
    std::uint64_t openVersion_=0;
    fs::path directory_;
    std::vector<std::string> choices_;
    bool camerasTab_=false, expanded_=false;
    GraphDocument& doc() { return session_.documentService<GraphDocument>(); }
    bool run(const std::string&,Json args=Json::object(),const std::string& merge={});
    void contents(const EditorPanelUi&);
    void syncSource();
    void binding(const EditorPanelUi&);
    void createGraph();
    void empty(const EditorPanelUi&);
    void toolbar(const EditorPanelUi&);
    void assets(const EditorPanelUi&);
    void addNode(const EditorPanelUi&);
    void cameras(const EditorPanelUi&);
    void inspector(const EditorPanelUi&);
    void bindSlot(const EditorPanelUi&);
    void preview(const EditorPanelUi&);
    void diagram(const EditorPanelUi&,bool wide);
    void properties(const EditorPanelUi&);
    void disconnect(const Graph&,std::size_t edge);
};
}
