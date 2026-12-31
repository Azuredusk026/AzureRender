#include "MixerSession.hpp"
#include "editor/EditorSession.hpp"
#include "runtime/AssetTypeRegistry.hpp"
#include "runtime/PresentationRuntime.hpp"
#include <algorithm>

namespace azurerender::audio_mixer {
EditRegistry::Restore MixerSession::checkpoint() {
    return [this,mix=deck.settings()] { deck.set(mix); };
}

void MixerSession::add(const EditorContext& context, const Json& args) {
    const auto bus = busIndex(args.at("bus"));
    Source source;
    source.asset = args.value("asset","");
    source.node = args.value("node","");
    if (source.asset.empty() == source.node.empty()) throw EditRejection("请选择一个项目资产或场景音源");
    if (!source.node.empty()) {
        const auto input = context.componentData(source.node,"azure.audio-source");
        if (!input.is_object() || !input.value("enabled",true) || input.value("asset","").empty())
            throw EditRejection("节点缺少可用的音源");
        source.asset = input.at("asset");
        source.volume = input.value("volume",1.F);
        source.start = input.value("startOffsetSeconds",0.);
        source.loop = input.value("loop",false);
    }
    source.loop = args.value("loop",source.loop);
    if (source.asset.find('\0') != std::string::npos || source.asset.rfind("engine:/",0)==0)
        throw EditRejection("请使用工程内音频");
    source.file = context.assets().resolveReference(source.asset);
    if (!assetTypeRegistry().matches(source.file,{"audio"})) throw EditRejection("请选择支持的音频文件");
    deck.add(std::move(source),bus);
}

void MixerSession::applyToSelection(EditorContext& context, std::size_t bus) const {
    const auto selection = context.selectedNodes();
    if (selection.empty()) throw EditRejection("请先选中带音源的场景节点");
    // A solo is a monitoring decision. Never bake its suppression of other buses.
    const auto mix = deck.settings().output(bus,false);
    const Json fields{{"master",mix.master},{"gain",mix.gain},{"muted",mix.muted},{"pitch",mix.pitch},
                      {"lowPassHz",mix.lowPassHz},{"highPassHz",mix.highPassHz},{"meter",mix.meter}};
    for (const auto index : selection) {
        const auto& id = context.scene().nodes.at(index).id;
        if (!context.componentData(id,"azure.audio-source").is_object())
            throw EditRejection("所选节点缺少音源 "+id);
        context.selectNodes({index});
        if (context.componentData(id,"azure.audio-mix").is_null()) context.addGameplayComponent("azure.audio-mix");
        context.setComponentFields("azure.audio-mix",fields);
    }
    context.selectNodes(selection);
}

void MixerSession::observePlay(EditorSession& session) {
    scene.clear();
    sceneDevice = false;
    auto* runtime = session.runtime();
    auto* presentation = session.presentation();
    if (!runtime || !presentation) return;
    sceneDevice = presentation->hasAudioDevice();
    runtime->world().each<game::AudioSource>([&](auto entity, const auto& source) {
        if (!source.enabled || source.asset.empty()) return;
        const auto* mix = runtime->world().tryGet<game::AudioMix>(entity);
        scene.push_back({runtime->nodeId(entity),source.asset,game::outputVolume(source.volume,mix),
                         presentation->audioEnvelope(entity),presentation->audioPosition(entity),
                         presentation->playing(entity),mix && mix->meter});
    });
}

void MixerSession::tick(EditorSession& session, double delta) {
    const bool drawn = visible && session.workspace().visible("audio-mixer");
    visible = false;
    try {
        if (!drawn || session.building() || session.playing()) {
            if (deck.running()) deck.pause();
        } else deck.tick(delta);
        if (drawn && session.playing()) observePlay(session);
        else { scene.clear(); sceneDevice = false; }
    } catch (const std::exception& failure) {
        deck.stop();
        error = failure.what();
    }
}

Json MixerSession::describe() const {
    const auto& settings = deck.settings();
    auto rows = settings.encode().at("buses");
    for (std::size_t i=0; i<buses.size(); ++i) {
        const auto& level = deck.levels()[i];
        rows[buses[i]].update(Json{{"peak",level.peak},{"rms",level.rms},{"hold",level.hold}});
    }
    auto tracks = Json::array();
    for (const auto& t : deck.tracks()) {
        const auto mix = settings.output(t.bus);
        tracks.push_back({{"id",t.id},{"bus",buses[t.bus]},{"node",t.source.node},{"asset",t.source.asset},
                          {"playing",deck.running() && deck.active(t)},{"cursor",deck.position(t)},
                          {"envelope",deck.envelope(t)},{"gain",game::outputVolume(t.source.volume,&mix)},
                          {"pitch",mix.pitch},{"lowPassHz",mix.lowPassHz},{"highPassHz",mix.highPassHz}});
    }
    auto live = Json::array();
    for (const auto& v : scene)
        live.push_back({{"node",v.node},{"asset",v.asset},{"gain",v.gain},{"envelope",v.envelope},
                        {"cursor",v.cursor},{"playing",v.playing},{"meter",v.metered}});
    return {{"preset",preset.name()},{"dirty",preset.dirty(settings)},{"listening",deck.listening()},
            {"running",deck.running()},{"paused",deck.paused()},{"frames",deck.frames()},
            {"voices",std::move(tracks)},{"buses",std::move(rows)},{"scene",std::move(live)},
            {"sceneDevice",sceneDevice},{"error",error}};
}
}
