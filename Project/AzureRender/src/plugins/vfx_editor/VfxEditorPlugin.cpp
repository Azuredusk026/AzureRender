#include "VfxEditorPlugin.hpp"
#include "EmitterPreview.hpp"
#include "editor/EditorSession.hpp"
#include "editor/plugins/EditorPluginContext.hpp"
#include <imgui.h>

namespace azurerender::vfx_editor {
namespace {
class SceneSource final : public ISceneViewSource {
public:
    explicit SceneSource(EditorSession& session) : session_(session) {}
    SceneViewSample sceneSample() const override {
        if (session_.playing() || session_.building()) return {};
        return session_.documentService<Preview>().sample(session_.context());
    }
private:
    EditorSession& session_;
};

class Plugin final : public IEditorPlugin {
public:
    void install(EditorPluginContext& c) override {
        if (!c.config.empty()) throw std::invalid_argument("Particle System uses scene emitters and accepts no project settings.");
        source_ = std::make_unique<SceneSource>(c.session);
        c.services.provide<ISceneViewSource>(*source_);
        c.documents.add<Preview>([](EditorContext&,EditService&) {
            return std::make_shared<Preview>();
        });
        registerEdits(c.commands,c.session);
        c.setWindowCategory("vfx-editor", "Effects");
        c.assets.add(AssetEditorDescriptor{"particle-system", "Particle System", "vfx.open",
            {}, {}, {}, Emitter::kTypeId, "Open in Particle System", "vfx-editor"});
        registerOverlay(c.overlays,c.session);
        c.views.observations.add("vfxEditor",[&s=c.session] {
            return s.documentService<Preview>().describe(s.context(),false);
        });
        c.views.endFrame.add("vfx-editor",[&s=c.session,&modes=c.services.modes] {
            if (modes.active()=="vfx-editor" && !s.playing() && !s.building())
                s.documentService<Preview>().tick(s.context(),ImGui::GetCurrentContext() ? ImGui::GetIO().DeltaTime : 0.);
        });
        c.panels.registerFactory({"panel.vfx-editor",1,{"editor.panel"},{}},
            [&s=c.session] { return makePanel(s); });
    }
    void shutdown() noexcept override { source_.reset(); }
private:
    std::unique_ptr<SceneSource> source_;
};
}

void registerPlugin(EditorPluginRegistry& registry) {
    registry.registerFactory({"vfx-editor",1,{"editor.panel","editor.document"},{}},
        [] { return std::make_unique<Plugin>(); });
}
}
