#pragma once
#include "GraphCanvas.hpp"
#include "GraphDocument.hpp"
#include "ui/Widgets.hpp"
#include "ui/localization/Localization.hpp"

namespace azurerender::animator_graph {
// Plugin vocabulary stays local. Shared captions still use the Studio catalog.
inline const char* caption(const char* english, const char* traditional) {
    return ui::tr(ui::language()==ui::Language::English ? english : traditional);
}
inline void hint(const char* text) {
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("%s",text);
}
enum class Inspector { State, Layer, Parameter, Transition };
struct Workspace {
    std::string document, file, newState, newParameter, maskPath;
    std::filesystem::path directory;
    std::vector<std::string> files;
    bool expanded = false;
    int newType = 0, newCondition = 0;
    std::size_t layer = 0, parameter = 0;
    ui::NodeGraphCanvasState canvas;
    Inspector inspector = Inspector::State;
    std::string error;
    void selectLayer(std::size_t index);
};

struct GraphPanel {
    EditorSession& session;
    GraphDocument& doc;
    Workspace& w;
    const EditorPanelUi& ui;
    std::shared_ptr<const Json> root;
    std::uint64_t revision;

    void observe(const std::string& key) const { ui.observe("animator."+key); }
    bool button(const char* text, const std::string& key, const char* tooltip,
                ui::ButtonVariant variant = ui::ButtonVariant::Default, bool disabled = false);
    bool beginProperties(const char* id) const;
    void field(const char* title, const std::string& key) const;
    bool run(const std::string& command, Json args = Json::object(), const std::string& merge = {});
    bool change(const std::string& action, Json args, const std::string& merge = {});
    bool patch(const std::string& kind, std::size_t index, Json fields, const std::string& merge = {});
    void draw();
    void bindingBar();
    void empty();
    void create(bool attach);
    bool browse(bool folder);
    void toolbar();
    void source();
    void layerPicker(float width);
    void addLayer();
    void layers();
    void parameters();
    void rigPreview();
    void inspector(const GraphCanvas& canvas);
    void stateInspector(const Json& graph, std::size_t index);
    void layerInspector();
    void parameterInspector();
    void transitionInspector(const Json& graph, const EdgeRef&);
    void connect(ui::NodeGraphId from, ui::NodeGraphId to);
    void disconnect(const EdgeRef& ref);
    void canvas(const GraphCanvas&, const LayerClock*);
    bool scalar(const char* label, const std::string& id, float& v, float lo, float hi);
    bool input(const std::string& key, const std::string& type, Json& value);
    void endGesture();
};
}
