#pragma once
#include "Graph.hpp"
#include "PreviewTextures.hpp"
#include "editor/viewport/ViewportOverlayRegistry.hpp"
#include "ecs/PostProcessVolume.hpp"
#include "runtime/camera/CameraRegistry.hpp"

namespace azurerender { class EditorSession; class EditRegistry; }
namespace azurerender::material_graph {
using Lines = std::vector<ViewportOverlayLine>;
using Volume = ecs::PostProcessVolumeComponent;
std::optional<Volume> volumeAt(const EditorContext&,const std::string& id);
Lines bounds(const Volume&,const std::string&);
void registerVolume(ViewportOverlayRegistry&,EditRegistry&,EditorSession&);

struct CameraLayer {
    CameraRenderRequest request;
    std::string target;
    Json view;
    Json describe() const;
};
std::vector<CameraLayer> resolveLayers(const EditorContext&);
Lines cameraFrames(const ViewportOverlayRequest&);

class CameraPreview {
public:
    ~CameraPreview();
    void install(ViewportOverlayRegistry&,EditRegistry&,EditorSession&,PreviewTextures&);
    void panel(EditorSession&,const EditorPanelUi&);
    Json describe(const EditorContext&);
    Json status() const;
    void draw(EditorSession&,PreviewTextures&,const EditorViewportCanvas&);
    void release() noexcept;
private:
    void refresh(const EditorContext&);
    void configure(const EditorContext&,const Json&);
    std::string document_, mode_="off", solo_, error_, invalid_;
    std::uint64_t revision_=0;
    std::vector<CameraLayer> layers_;
    std::map<std::string,std::uint64_t> handles_;
    std::function<Json(const std::string&,const Json&)> operation_;
    float opacity_=.5F;
    bool ready_=false;
    double retry_=0;
};
}
