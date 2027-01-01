#pragma once
#include "ParticlePool.hpp"
#include "editor/plugins/EditorPreview.hpp"
#include "scene/ParticleEmitter.hpp"

namespace azurerender {
class EditorSession;
class EditRegistry;
class ViewportOverlayRegistry;
class IEditorPanel;
namespace vfx_editor {
using Emitter = scene::ParticleEmitter;
const Emitter* emitter(const SceneNode*);

class Preview {
public:
    void transport(const EditorContext&, const std::string& action, double seconds);
    void tick(const EditorContext&, double delta);
    SceneViewSample sample(const EditorContext&) const;
    Json describe(const EditorContext&, bool details);
    const char* attachIssue(const EditorContext&);
    bool running() const { return running_; }
    bool active() const { return !target_.empty(); }
    double seconds() const { return seconds_; }
    PoolCache cache;

private:
    std::string incompatibleResource_;
    std::uint64_t incompatibleVersion_ = 0;
    bool running_ = false;
    double seconds_ = 0.;
    std::string target_;
    mutable std::uint64_t revision_ = 0;
    mutable std::shared_ptr<const SceneDocument> frame_;
};

void registerEdits(EditRegistry&, EditorSession&);
void registerOverlay(ViewportOverlayRegistry&, EditorSession&);
std::unique_ptr<IEditorPanel> makePanel(EditorSession&);
}
}
