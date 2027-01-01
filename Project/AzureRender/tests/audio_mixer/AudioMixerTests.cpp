#include "plugins/audio_mixer/AudioMixerPlugin.hpp"
#include "plugins/audio_mixer/MixerSession.hpp"
#include "editor/EditorSession.hpp"
#include "editor/plugins/EditorPlugins.hpp"
#include "editor/shell/AssetCreation.hpp"
#include "editor/shell/AssetEditorActions.hpp"
#include "runtime/PresentationRuntime.hpp"
#include <chrono>
#include <cmath>
#include <fstream>
#include <iostream>
#include <thread>

using namespace azurerender;
using namespace azurerender::audio_mixer;
namespace fs = std::filesystem;
namespace {
void check(bool passed,const char* message) {
    if (!passed) throw std::runtime_error(message);
}
void near(double value,double expected,double range,const char* label) {
    if (std::abs(value-expected)>range || !std::isfinite(value))
        throw std::runtime_error(std::string(label)+" measured "+std::to_string(value)+", expected "+std::to_string(expected));
}

void wave(const fs::path& path, int phase) {
    constexpr unsigned n = 48000;
    std::ofstream out(path,std::ios::binary);
    const auto put = [&](unsigned value,unsigned count) {
        for (unsigned i=0; i<count; ++i) out.put(static_cast<char>((value>>(8*i))&255));
    };
    out<<"RIFF"; put(36+n*2,4); out<<"WAVEfmt "; put(16,4); put(1,2); put(1,2);
    put(n,4); put(n*2,4); put(2,2); put(16,2); out<<"data"; put(n*2,4);
    for (unsigned i=0; i<n; ++i) {
        const auto sample = phase ? std::lround(phase*8192*std::sin(6.283185307179586*i/48.)) : (i%240==0 ? 16384 : 0);
        put(static_cast<std::uint16_t>(sample),2);
    }
    check(out.good(),"WAV fixture failed");
}

void verifyPCM(const fs::path& assets) {
    MixerDeck deck;
    Source tone;
    tone.file = assets/"sine.wav";
    deck.add(tone,1);
    Source opposite;
    opposite.file = assets/"inverse.wav";
    deck.add(opposite,2);
    deck.step(4800);
    const auto normal = deck.levels()[1];
    check(normal.peak>.1F && normal.rms>.05F,"No real PCM");
    near(normal.peak/normal.rms,std::sqrt(2.),.01,"Sine crest factor");
    near(deck.levels()[0].peak,0.,1e-6,"Stereo sample cancellation");
    deck.remove(2);
    deck.step(4800);
    near(deck.levels()[0].peak,normal.peak,.0001,"Removed bus still present");
    deck.add(tone,1);
    deck.step(4800);
    near(deck.levels()[1].peak,2*normal.peak,.001,"Shared bus did not sum both voices");
    deck.clear();
    tone.file = assets/"pulse.wav";
    deck.add(tone,4);
    deck.step(4800);
    const auto pulse = deck.levels()[4];
    near(pulse.peak/pulse.rms,std::sqrt(240.),.1,"Impulse RMS window");
    std::cout<<"Sine peak="<<normal.peak<<" rms="<<normal.rms<<" impulse peak="<<pulse.peak
             <<" rms="<<pulse.rms<<" opposite-phase cancellation passed\n";
    deck.clear();
    tone.loop = false;
    tone.start = .98;
    deck.add(tone,6);
    deck.start();
    for (int i=0; i<3; ++i) deck.tick(.05);
    check(!deck.running() && !deck.listening() && deck.levels()[0].peak==0,"One-shot cleanup");
}

Json read(const fs::path& path) {
    std::ifstream in(path);
    return Json::parse(in);
}

void exercise(const fs::path& root) {
    const auto project = root/"project.azureproject", assets = root/"assets", file = assets/"Bus.azuremix";
    Project::create(root,"Audio");
    auto manifest = read(project);
    manifest["plugins"] = {"audio_mixer"};
    manifest["startupScene"] = "assets:/sources.azurelevel";
    std::ofstream(project)<<manifest.dump();
    std::ofstream(assets/"sources.azurelevel")<<R"({"schemaVersion":1,"id":"sources","sceneType":"sample","resources":[],"nodes":[]})";
    wave(assets/"sine.wav",1);
    wave(assets/"inverse.wav",-1);
    wave(assets/"pulse.wav",0);
    verifyPCM(assets);
    EditorPluginRegistry catalog;
    registerPlugin(catalog);
    auto context = EditorContext::openProject(project);
    EditorSession session(context,catalog);
    const auto edit = [&](const std::string& command,Json args = nullptr,const std::string& key = "") {
        if (args.is_null()) args = Json::object();
        const auto result = session.edit(command,std::move(args),key);
        if (!result) throw std::runtime_error(command+" failed: "+result.diagnostics.dump());
        return result.value;
    };
    const auto bus = [&](const char* name,const char* field,Json value) {
        return edit("mixer.control",{{"bus",name},{field,std::move(value)}});
    };
    const auto step = [&] { return edit("mixer.transport",{{"action","step"},{"frames",2400}}); };
    const auto describe = [&] { return edit("mixer.describe"); };
    const auto rms = [](const Json& j,const char* name) {return j.at("buses").at(name).at("rms").get<double>();};
    check(session.plugins().windowGroups().at("Audio")==std::vector<std::string>{"audio-mixer"},"Audio category");
    const auto* editor = session.assetEditors().find("unknown","Mix.AZUREMIX");
    check(editor && editor->panelId=="audio-mixer" && editor->createMenuLabel=="Audio Mixer Preset",
          "Mixer preset registration");
    fs::create_directory(assets/"Presets");
    const auto [presetId,reference] = asset_creation::createRegistered(session,*editor,"assets:/Presets");
    check(reference.rfind("assets:/Presets/",0)==0 && read(context->assets().resolve(presetId))==MixSettings{}.encode()
          && !context->dirty(),"Create indexed preset in Project folder without scene changes");
    check(!session.edit(editor->createOperation,{{"destination",reference}}) &&
          !session.edit(editor->createOperation,{{"destination","assets:/bad.wav"}}) &&
          !session.edit(editor->createOperation,{{"destination","assets:/Presets/../bad.azuremix"}}),
          "Unsafe mixer preset creation");
    asset_editor::activate(session,*editor,{{"asset",presetId}});
    check(session.workspace().consumePanelFocus("audio-mixer") && describe()["preset"]==reference &&
          !describe()["dirty"].get<bool>(),"Double-click preset by UUID");
    bus("Voice","pitch",1.5);
    bus("BGM","gain",.4);
    bus("BGM","solo",true);
    const auto reset = edit("mixer.reset",{{"bus","BGM"}});
    check(reset["buses"]["BGM"]["gain"]==1 && reset["buses"]["BGM"]["solo"]==false &&
          reset["buses"]["Voice"]["pitch"]==1.5,"Reset Bus must preserve other channels");
    edit("history.undo");
    check(describe()["buses"]["BGM"]["solo"] && describe()["buses"]["BGM"]["gain"]<.5,"Bus reset undo");
    edit("history.redo");
    edit("mixer.save");
    check(!describe()["dirty"].get<bool>() && read(context->assets().resolve(presetId))["buses"]["Voice"]["pitch"]==1.5,
          "Binding bar save did not target the active preset");
    edit("mixer.reset");
    check(!session.edit("mixer.load",{{"asset",context->assets().idForPath("assets:/pulse.wav")}}) &&
          describe()["preset"]==reference && describe()["dirty"],"A wrong asset replaced the preset");
    const auto copy = asset_creation::createRegistered(session,*editor,"assets:/Presets");
    check(copy.first!=presetId && copy.second!=reference, "Preset names must not collide");
    check(!session.edit("mixer.load",{{"asset",copy.first}}) && describe()["dirty"] &&
          describe()["preset"]==reference,"Asset activation must protect the unsaved mix");
    asset_editor::activate(session,*editor,{{"asset",presetId}});
    check(describe()["dirty"] && describe()["buses"]["Voice"]["pitch"]==1, "Reopening a dirty mix discarded it");
    edit("mixer.load",{{"path",reference}});
    check(!describe()["dirty"].get<bool>() && describe()["buses"]["Voice"]["pitch"]==1.5, "Explicit reload");
    edit("mixer.load",{{"asset",copy.first}});
    check(describe()["preset"]==copy.second && describe()["buses"]["Voice"]["pitch"]==1, "Switch preset");
    edit("history.undo");
    check(describe()["preset"]==reference && describe()["buses"]["Voice"]["pitch"]==1.5 &&
          !describe()["dirty"].get<bool>(), "Undo load must restore the file binding and saved mix together");
    edit("history.redo");
    check(describe()["preset"]==copy.second && !describe()["dirty"].get<bool>(), "Redo load must restore binding");
    // Binding history must preserve the newest successful save of each file,
    // including when several earlier loads of the same path are on the stack.
    const auto presetCopy = context->assets().resolve(copy.first);
    edit("mixer.load",{{"asset",presetId}});
    edit("mixer.load",{{"asset",copy.first}});
    bus("BGM","gain",.625);
    edit("mixer.save");
    const auto written = read(presetCopy);
    for (int i=0;i<3;++i) edit("history.undo");
    check(describe()["preset"]==copy.second && describe()["buses"]["BGM"]["gain"]==1 && describe()["dirty"],
          "Undo to an earlier load must compare against the latest saved preset");
    edit("history.undo");
    check(describe()["preset"]==reference && !describe()["dirty"].get<bool>(), "Independent preset baselines");
    for (int i=0;i<3;++i) edit("history.redo");
    check(describe()["preset"]==copy.second && describe()["dirty"], "Redo load must preserve the saved baseline");
    edit("history.redo");
    check(!describe()["dirty"].get<bool>() && read(presetCopy)==written, "Redo to the saved mix must be clean");
    edit("mixer.save");
    auto external = written;
    external["buses"]["BGM"]["gain"] = .25;
    std::ofstream(presetCopy)<<external.dump();
    edit("history.undo");
    edit("history.redo");
    check(!session.edit("mixer.save") && read(presetCopy)==external, "History must not approve an external write");
    edit("mixer.load",{{"path",copy.second}});
    edit("mixer.reset");
    edit("mixer.save");
    const auto empty = context->documentContent();
    check(describe()["routedSources"]==0,"Expected an unrouted scene");
    const auto source = edit("mixer.add-source",{{"bus","Voice"},{"asset","assets:/sine.wav"}});
    const auto object = source.at("node").get<std::string>();
    const auto audio = context->componentData(object,"azure.audio-source");
    check(!audio.at("autoplay").get<bool>() && context->assets().resolveReference(audio.at("asset"))==assets/"sine.wav"
          && context->componentData(object,"azure.audio-mix").at("meter") && describe()["routedSources"]==1,
          "Quick start must create a routed, silent Audio Source");
    check(!session.edit("mixer.add-source",{{"node",object},{"bus","Voice"}}),"Cannot replace an existing source");
    edit("history.undo");
    check(context->documentContent()==empty && describe()["routedSources"]==0,"Source and route must undo together");
    edit("history.redo");
    check(describe()["routedSources"]==1,"Route redo");
    edit("history.undo");
    edit("node.create",{{"id","speaker"}});
    check(!session.edit("mixer.add-source",{{"node","old"},{"bus","SFX"}}) &&
          !session.edit("mixer.add-source",{{"node","speaker"},{"asset",presetId},{"bus","SFX"}}),
          "Stale node or unsupported clip accepted");
    edit("mixer.add-source",{{"node","speaker"},{"bus","SFX"}});
    check(context->componentData("speaker","azure.audio-source")["asset"]=="" && describe()["routedSources"]==0,
          "An unassigned source still needs guidance");
    edit("history.undo");
    edit("history.undo");
    for (std::size_t i=1; i<buses.size(); ++i)
        edit("mixer.add",{{"bus",buses[i]},{"asset",i==4 ? "assets:/pulse.wav" : "assets:/sine.wav"}});
    const auto initial = step();
    check(initial.at("voices").size()==6 && !initial.at("listening").get<bool>(),"Expected six silent-loopback voices");
    for (const auto* name : buses) check(rms(initial,name)>0,"Empty native bus");
    const auto before = rms(initial,"BGM");
    edit("mixer.control",{{"bus","BGM"},{"gain",.7}},"gain");
    edit("mixer.control",{{"bus","BGM"},{"gain",.25}},"gain");
    session.edits().endContinuousEdit();
    const auto gain = step();
    near(rms(gain,"BGM"),before*.25,.0001,"Independent BGM gain");
    near(rms(gain,"Ambient"),before,.0001,"Ambient bleed");
    edit("history.undo");
    near(rms(step(),"BGM"),before,.0001,"Unmerged gain gesture");
    edit("history.redo");
    bus("Master","gain",.5);
    const auto master = step();
    near(rms(master,"BGM"),before*.125,.0001,"Master gain");
    near(rms(master,"Ambient"),before*.5,.0001,"Independent ambient bus");
    bus("BGM","muted",true);
    const auto muted = step();
    check(rms(muted,"BGM")==0 && muted["voices"][0]["cursor"]>master["voices"][0]["cursor"] &&
          muted["voices"][0]["envelope"]>.05,"Mute stopped cursor or source metering");
    bus("BGM","solo",true);
    const auto solo = step();
    check(rms(solo,"Ambient")==0 && rms(solo,"BGM")>0 && solo["buses"]["BGM"]["muted"]==false,
          "Solo failed to lift mute");
    bus("Ambient","solo",true);
    const auto switched = step();
    check(switched["buses"]["BGM"]["solo"]==false && rms(switched,"BGM")==0 &&
          rms(switched,"Master")==rms(switched,"Ambient"),"Solo selection is not exclusive");
    bus("Ambient","muted",true);
    check(rms(step(),"Voice")>0 && describe()["buses"]["Ambient"]["solo"]==false,"Mute failed to clear solo");
    bus("Master","muted",true);
    check(rms(step(),"Master")==0,"Master mute");
    edit("mixer.reset");
    bus("Master","lowPassHz",5000);
    bus("BGM","lowPassHz",100);
    bus("Voice","highPassHz",15000);
    bus("Master","highPassHz",50);
    // The voice processor runs before the decoder's read-ahead buffer. Measure
    // both the changeover window and a complete subsequent PCM window.
    const auto settling = step();
    std::cout<<"Filter changeover BGM="<<rms(settling,"BGM")<<" Voice="<<rms(settling,"Voice")
             <<" next cursor="<<settling["voices"][0]["cursor"]<<'\n';
    check(rms(settling,"BGM")<before && rms(settling,"Voice")<before,"Filter did not engage");
    const auto filtered = step();
    std::cout<<"Filters baseline="<<before<<" BGM="<<rms(filtered,"BGM")<<" Voice="<<rms(filtered,"Voice")
             <<" Ambient="<<rms(filtered,"Ambient")<<'\n';
    check(rms(filtered,"BGM")<.2*before && rms(filtered,"Voice")<.2*before && rms(filtered,"Ambient")>.8*before,
          "Native high and low pass response");
    check(filtered["voices"][0]["lowPassHz"]==100 && filtered["voices"][2]["lowPassHz"]==5000 &&
          filtered["voices"][0]["highPassHz"]==50 && filtered["voices"][2]["highPassHz"]==15000,"Filter linkage");
    bus("Master","pitch",1.25);
    bus("BGM","pitch",1.6);
    edit("mixer.transport",{{"action","stop"}});
    const auto faster = step();
    std::cout<<"Cursor at 2x and 1.25x: "<<faster["voices"][0]["cursor"]<<" "<<faster["voices"][2]["cursor"]<<'\n';
    near(faster["voices"][0]["cursor"],.1,.005,"Native pitch cursor");
    near(faster["voices"][2]["cursor"],.0625,.005,"Master pitch cursor");

    const Json preset{{"path","assets:/Bus.azuremix"}};
    bus("BGM","solo",true);
    edit("mixer.save",preset);
    const auto saved = read(file);
    check(!saved.contains("voices") && !saved.contains("device") && describe()["dirty"]==false,"Unsafe preset");
    edit("mixer.reset");
    edit("mixer.load",preset);
    check(describe()["voices"][0]["pitch"]==2 && describe()["buses"]["BGM"]["solo"]==true,"Preset restoration");
    const auto state = describe();
    for (const Json& bad : std::vector<Json>{{{"bus","BGM"},{"gain",2}},{{"bus","Master"},{"solo",true}},
             {{"bus","FX"},{"pitch",1.2}},{{"bus","Voice"},{"muted",true},{"solo",true}},
             {{"bus","SFX"},{"lowPassHz",25000}},{{"bus","Foley"},{"highPassHz",-1}},{{"bus","UI"},{"pitch",0}}})
        check(!session.edit("mixer.control",bad),"Accepted invalid channel");
    check(!session.edit("mixer.save",{{"path","assets:/../bad.azuremix"}}) &&
          !session.edit("mixer.save",{{"path","engine:/assets_public/bad.azuremix"}}) &&
          !session.edit("mixer.add",{{"bus","Master"},{"asset","assets:/sine.wav"}}) &&
          !session.edit("mixer.add",{{"bus","Ambient"},{"asset","assets:/sources.azurelevel"}}),"Escaped project or type");
    auto corrupt = saved;
    corrupt["buses"]["Voice"]["solo"] = true;
    std::ofstream(file)<<corrupt.dump();
    check(!session.edit("mixer.load",preset) && !session.edit("mixer.save",preset) &&
          read(file)==corrupt && describe()==state,"Invalid or external mix changed the session");
    std::ofstream(file)<<saved.dump();
    EditorSession second(EditorContext::openProject(project),catalog);
    check(!second.edit("mixer.save",preset),"Blind overwrite");
    check(static_cast<bool>(second.edit("mixer.load",preset)) &&
          second.documentService<MixerSession>().deck.settings().encode()==saved,"Preset reopen");
    check(second.edit("mixer.describe").value.at("voices").empty(),"Preset auto-started voices");

    edit("mixer.transport",{{"action","clear"}});
    const auto id = context->assets().idForPath("assets:/sine.wav");
    edit("node.create",{{"id","tone"}});
    edit("component.add",{{"type","azure.audio-source"}});
    edit("component.fields",{{"type","azure.audio-source"},{"values",{{"asset",id},{"volume",.4},
        {"loop",true},{"autoplay",true},{"startOffsetSeconds",.1}}}});
    edit("mixer.add",{{"node","tone"},{"bus","Voice"}});
    check(describe()["voices"][0]["cursor"]>.09,"Lost offset");
    edit("mixer.apply",{{"bus","Voice"}});
    const auto applied = context->componentData("tone","azure.audio-mix");
    check(applied.at("muted")==false && applied.at("pitch")==1.25 && applied.at("highPassHz")==15000 &&
          applied.at("meter")==true,"Scene mix includes monitoring solo or lost settings");
    edit("history.undo");
    check(context->componentData("tone","azure.audio-mix").is_null(),"Scene undo");
    edit("history.redo");
    edit("document.save");
    RuntimeLifecycle runtime;
    LevelSession levels(Project::load(project),runtime);
    runtime.start();
    PresentationRuntime playback(runtime,levels.assets(),false);
    playback.update(.1);
    check(playback.errors().empty() && playback.mixedEnergy()>0 && playback.audioEnvelope(runtime.entity("tone"))>0,
          "Reopened source did not reach native scene playback");

    // A muted hardware path checks the watchdog without audible test output.
    bus("Master","muted",true);
    edit("mixer.transport",{{"action","play"}});
    check(!session.edit("mixer.listen",{{"device",true}}) && describe()["listening"]==false,"Unconfirmed playback");
    const auto device = session.edit("mixer.listen",{{"device",true},{"confirm",true}});
    if (device) {
        check(describe()["listening"]==true,"Device confirmation");
        const auto end = std::chrono::steady_clock::now()+std::chrono::seconds(7);
        while (std::chrono::steady_clock::now()<end && session.documentService<MixerSession>().deck.listening())
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        check(describe()["listening"]==false,"Watchdog did not silence device independently of UI frames");
        std::cout<<"Muted device opened and watchdog expired\n";
    } else {
        check(device.diagnostics.at(0).at("message").get<std::string>().find("Audio device unavailable")!=std::string::npos &&
              describe()["listening"]==false,"Unexpected device failure");
        std::cout<<"Device unavailable; silent fallback only\n";
    }
    edit("mixer.transport",{{"action","stop"}});
    check(describe()["frames"]==0 && rms(describe(),"Master")==0,"Stop state");
    std::cout<<"Six buses, gain/solo/mute, filters, pitch, presets, scene writeback and playback passed\n";
}
}
int main() try {
    const auto root = fs::temp_directory_path()/("mixer-"+newDocumentIdentity());
    exercise(root);
    fs::remove_all(root);
    return 0;
} catch (const std::exception& error) {
    std::cerr<<error.what()<<'\n';
    return 1;
}
