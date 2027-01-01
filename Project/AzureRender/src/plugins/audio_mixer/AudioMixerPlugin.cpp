#include "AudioMixerPlugin.hpp"
#include "MixerSession.hpp"
#include "editor/EditorSession.hpp"
#include "editor/commands/EditorOperationGroups.hpp"
#include "editor/plugins/EditorPluginContext.hpp"
#include <imgui.h>

namespace azurerender::audio_mixer {
std::unique_ptr<IEditorPanel> makePanel(EditorSession&);

namespace {
MixerSession& current(EditorSession& session) { return session.documentService<MixerSession>(); }

void registerActions(EditRegistry& registry, EditorSession& session) {
    using editor_commands::schema;
    const editor_commands::ParameterTypes type;
    const auto checkpoint = [&session] { return current(session).checkpoint(); };
    registerPresets(registry, session);
    registry.add({"mixer.describe",1,schema()},[&session](EditorContext&,const Json&) {
        return current(session).describe();
    });
    registry.addSession({"mixer.control",1,controlSchema(),false,false,true},
        [&session](EditorContext&,const Json& args) {
            auto& state = current(session);
            state.deck.set(state.deck.settings().changed(args));
            return state.describe();
        },checkpoint,{false,true,"bus",false,"audio-mixer"});
    registry.addSession({"mixer.reset",1,schema({{"bus",type.text}}),false,false,true},[&session](EditorContext&,const Json& args) {
        auto& state = current(session);
        MixSettings mix;
        if (args.contains("bus")) {
            const auto index = busIndex(args.at("bus"),true);
            mix = state.deck.settings();
            mix.channels[index] = {};
            if (mix.solo == index) mix.solo = 0;
        }
        state.deck.listen(false,false);
        state.deck.set(mix);
        return state.describe();
    },checkpoint,{false,false,{},false,"audio-mixer"});
    registry.add({"mixer.add-source",1,schema({{"bus",type.text},{"node",type.text},{"asset",type.text}},{"bus"}),
                  true,true,true},[&session](EditorContext& candidate,const Json& args) {
        return current(session).addSource(candidate,args);
    });
    registry.add({"mixer.apply",1,schema({{"bus",type.text}},{"bus"}),true,true,true},
        [&session](EditorContext& candidate,const Json& args) {
            current(session).applyToSelection(candidate,busIndex(args.at("bus")));
            return Json{{"affected",candidate.selectedNodes().size()}};
        });

    // Transport and audition commands own transient native handles, not document history.
    const auto add = [&](std::string key,Json spec,auto operation) {
        registry.add({"mixer."+key,1,std::move(spec),false,false,true},
            [&session,operation](EditorContext& context,const Json& args) {
                auto& state = current(session);
                operation(state,context,args);
                state.error.clear();
                return state.describe();
            });
    };
    add("add",schema({{"asset",type.text},{"node",type.text},{"bus",type.text},{"loop",type.boolean}},{"bus"}),
        [](MixerSession& state,const EditorContext& context,const Json& args) { state.add(context,args); });
    add("remove",schema({{"id",{{"type","integer"},{"minimum",1},{"maximum",4294967295U}}}},{"id"}),
        [](MixerSession& state,const EditorContext&,const Json& args) { state.deck.remove(args.at("id")); });
    add("transport",schema({{"action",type.text},{"frames",{{"type","integer"},{"minimum",1},{"maximum",12000}}}},
                           {"action"}),[](MixerSession& state,const EditorContext&,const Json& args) {
        const auto command = args.at("action").get<std::string>();
        if (command=="play") state.deck.start();
        else if (command=="pause") state.deck.pause();
        else if (command=="stop") state.deck.stop();
        else if (command=="clear") state.deck.clear();
        else if (command=="step") state.deck.step(args.value("frames",800U));
        else throw EditRejection("Unknown playback action.");
    });
    add("listen",schema({{"device",type.boolean},{"confirm",type.boolean}},{"device"}),
        [](MixerSession& state,const EditorContext&,const Json& args) {
            state.deck.listen(args.at("device"),args.value("confirm",false));
        });
}

class Plugin final : public IEditorPlugin {
public:
    void install(EditorPluginContext& c) override {
        c.registerDirtyDocument<MixerSession>([](EditorContext& context,EditService&) {
            return std::make_shared<MixerSession>(context);
        });
        registerActions(c.commands,c.session);
        c.setWindowCategory("audio-mixer", "Audio");
        c.assets.add(AssetEditorDescriptor{"audio-mixer-preset", "Audio Mixer Preset", "mixer.load",
            "Audio Mixer Preset", "mixer.create", {".azuremix"}, {}, {}, "audio-mixer"});
        c.views.observations.add("audioMixer",[&s=c.session] { return current(s).describe(); });
        c.views.endFrame.add("audio-mixer",[this,&s=c.session] {
            auto& mixer = current(s);
            if (const auto previous = active_.lock(); previous.get()!=&mixer) {
                if (previous) previous->deck.pause();
                active_ = mixer.shared_from_this();
            }
            mixer.tick(s,ImGui::GetCurrentContext() ? ImGui::GetIO().DeltaTime : 0.);
        });
        c.panels.registerFactory({"panel.audio-mixer",1,{"editor.panel"},{}},
            [&s=c.session] { return makePanel(s); });
    }
    void shutdown() noexcept override {
        if (const auto state = active_.lock()) state->deck.pause();
        active_.reset();
    }
private:
    std::weak_ptr<MixerSession> active_;
};
}

void registerPlugin(EditorPluginRegistry& registry) {
    registry.registerFactory({"audio-mixer",1,{"editor.panel"},{}},[] { return std::make_unique<Plugin>(); });
}
}
