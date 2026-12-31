#include "plugins/narrative/NarrativePlugin.hpp"
#include "plugins/narrative/NarrativeDocument.hpp"
#include "editor/EditorContext.hpp"
#include "StoryDiagnosticsCases.hpp"
#include "StoryGraphViewCases.hpp"
#include "StoryChoiceCases.hpp"
#include "StoryVariableCases.hpp"
#include "StoryCastCases.hpp"
#include "StoryLayoutCases.hpp"
#include "editor/commands/DocumentVersion.hpp"
#include "plugins/narrative/authoring/TimelineAudition.hpp"
#include "plugins/narrative/document/StoryTimeline.hpp"
#include "plugins/narrative/authoring/StorySourceSession.hpp"
#include <thread>
#include "editor/EditorSession.hpp"
#include "assets/Scene2D.hpp"
#include "editor/workbench/WorkbenchPresetService.hpp"
#include "runtime/LuaDataset.hpp"
#include "runtime/LuaLibrarySet.hpp"
#include "plugins/narrative/authoring/StoryStrings.hpp"

#include <filesystem>
#include <algorithm>
#include <fstream>
#include <iostream>
#include <iterator>
#include <sstream>
#include <stdexcept>

namespace {
using namespace azurerender;
using Json = nlohmann::json;

void require(bool value, const char* message) {
    if (!value) throw std::runtime_error(message);
}

Json readStory(const std::filesystem::path& path) {
    std::ifstream stream(path);
    std::size_t remaining = lua_data::dataValues;
    std::stringstream bytes;
    bytes << stream.rdbuf();
    return lua_data::parseDataset(bytes.str(), remaining);
}

std::string raw(const std::filesystem::path& path) {
    std::ifstream file(path, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(file), {});
}

// Use identical timestamps for all external edits, including valid replacements.
void replaceAtSameTime(const std::filesystem::path& path, const std::string& bytes) {
    const auto stamp = std::filesystem::last_write_time(path);
    std::ofstream(path, std::ios::binary | std::ios::trunc) << bytes;
    std::filesystem::last_write_time(path, stamp);
    require(raw(path) == bytes && std::filesystem::last_write_time(path) == stamp, "Invalid test fixture");
}

void chapterFiles(const std::filesystem::path& project) {
    namespace fs=std::filesystem;
    const auto assets=project.parent_path()/"assets";
    const auto table=assets/"story.azluadata", manifest=assets/"story.azlualibs";
    const auto first=assets/"story.station.azluadata", second=assets/"story.light.azluadata";
    const auto initial=raw(table), libraries=raw(manifest);
    auto doc=Json::parse(initial);
    auto& book=doc["value"];
    book["chapters"][0]["scenes"][0]["nodes"]={"pan","quiet"};
    book["chapters"].push_back({{"id","light"},{"title","Daybreak"},{"scenes",Json::array({
        {{"id","rail"},{"title","Train"},{"nodes",Json::array({"signal"})}}})}});
    const auto combined=doc.dump(2)+"\n";
    replaceAtSameTime(table,combined);
    {
        auto context=EditorContext::openProject(project);
        EditorSession session(context, narrative::catalog());
        auto& source=narrative::source(session);
        require(source.document()==book,"Single-file source changed before split");
        std::ofstream(second)<<"reserved";
        require(!session.edit("story.source.split") && raw(second)=="reserved" && !fs::exists(first) &&
                raw(table)==combined && raw(manifest)==libraries,"Split replaced an unrelated file");
        fs::remove(second);
#ifdef _WIN32
        {
            // The manifest is published last. A live Win32 read handle denies
            // rename, after the chapter paths and the new root were written.
            std::ifstream busy(manifest,std::ios::binary);
            require(busy.good() && !session.edit("story.source.split") && raw(table)==combined &&
                    raw(manifest)==libraries && !fs::exists(first) && !fs::exists(second),
                    "Failed manifest publication left a partial split");
        }
#endif
        require(bool(session.edit("story.source.split")), "Chapter split command failed");
        require(source.status().at("modules")==2 && source.document()==book && readStory(second).at("nodes").size()==1 &&
                !readStory(table).contains("nodes") && !readStory(table).contains("chapters"), "Split lost source data");
        const auto rootBytes=raw(table), firstBytes=raw(first), secondBytes=raw(second), setBytes=raw(manifest);
        require(session.edit("history.undo") && raw(table)==combined && raw(manifest)==libraries &&
                !fs::exists(first) && !fs::exists(second),"Undo split lost bytes or left stale files");
        require(session.edit("history.redo") && raw(table)==rootBytes && raw(first)==firstBytes &&
                raw(second)==secondBytes && raw(manifest)==setBytes,"Redo split changed bytes");
        require(!session.edit("story.source.split"),"Splitting the same chapter set twice was accepted");
        variable_test::editCatalog(session);
        require(raw(table)==rootBytes && raw(first)==firstBytes && raw(second)==secondBytes && raw(manifest)==setBytes,
                "Variable edits failed to restore the exact source files");
        choice_test::editBranch(session);
        require(raw(table)==rootBytes && raw(first)==firstBytes && raw(second)==secondBytes && raw(manifest)==setBytes,
                "Choice edits failed to restore chapter bytes");
        const auto patch=[&](const std::string& text) {
            return bool(session.edit("story.node.patch",{{"node","signal"},{"field","text"},{"value",text}}));
        };
        const auto touch=fs::last_write_time(first);
        require(patch("New signal") && raw(first)==firstBytes && fs::last_write_time(first)==touch &&
                raw(manifest)==setBytes && raw(table)==rootBytes && readStory(second)["nodes"][0]["text"]=="New signal",
                "One line rewrote adjacent chapters or the shared header");
        const auto newSecond=raw(second);
        require(session.edit("story.node.insert",{{"id","inChapter"},{"after","signal"},{"text","New line"}}) &&
                readStory(second).at("nodes").size()==2 && raw(first)==firstBytes &&
                session.edit("history.undo") && raw(second)==newSecond,
                "Inserting after a second-chapter node changed the first chapter");
        replaceAtSameTime(first,firstBytes+" ");
        require(!patch("unsafe") && !session.edit("history.undo") && raw(first)==firstBytes+" " &&
                raw(second)==newSecond,"A concurrent chapter edit was overwritten");
        replaceAtSameTime(first,firstBytes);
        require(session.edit("history.undo") && raw(second)==secondBytes && session.edit("history.redo") &&
                raw(second)==newSecond,"Chapter edit history failed");
        auto invalid=Json::parse(newSecond);
        invalid["value"]["nodes"][0]["audio"][0]["entity"]="lost-recording";
        replaceAtSameTime(second,invalid.dump());
        const auto report=session.edit("story.check").value;
        const auto& issues=report.at("issues");
        require(report.at("errors")==1 && issues[0].at("node")=="signal" && issues[0].at("code")=="missing-audio" &&
                issues[0].at("file")=="assets:/story.light.azluadata" && issues[0].at("field")=="audio[0].entity" &&
                raw(second)==invalid.dump(),"Broken recording was not traced to its chapter file");
        replaceAtSameTime(second,"{");
        require(!session.edit("story.source.reload") && source.document()["nodes"][2]["text"]=="New signal",
                "Invalid chapter displaced last valid document");
        auto recovered=Json::parse(newSecond);
        recovered["value"]["nodes"][0]["text"]="Old signal";
        replaceAtSameTime(second,recovered.dump(2)+"\n");
        require(session.edit("story.source.reload") && source.document()["nodes"][2]["text"]=="Old signal",
                "External chapter recovery was not visible");
        recovered["value"]["nodes"][0]["id"]="pan";
        replaceAtSameTime(second,recovered.dump());
        require(!session.edit("story.source.reload") && source.diagnostic().find("story.light.azluadata")!=std::string::npos,
                "Wrong chapter membership was not diagnosed with the file path");
        replaceAtSameTime(second,newSecond);
        require(session.edit("story.source.reload") && narrative::playFrom(session, "signal") && session.execute(EditorCommand::Stop),
                "Chapter preview did not start and stop");
    }
    // Fill two real data files with authored lines, each within the per-file
    // limit, while their combined text exceeds the old dataset allowance.
    for (const auto& path : {first,second}) {
        auto file=Json::parse(raw(path));
        auto& v=file["value"];
        const auto id=v["chapters"][0]["id"].get<std::string>();
        for (int i=0;i<55;++i) {
            const auto key=id+std::to_string(i);
            v["chapters"][0]["scenes"][0]["nodes"].push_back(key);
            v["nodes"].push_back({{"id",key},{"preset","dusk"},{"text",std::string(40000,'x')},
                                  {"speaker","Nia"},{"duration",1.0},{"next","pan"}});
        }
        replaceAtSameTime(path,file.dump());
    }
    {
        auto context=EditorContext::openProject(project);
        EditorSession session(context, narrative::catalog());
        auto& source=narrative::source(session);
        require(fs::file_size(first)+fs::file_size(second)>4*1024*1024 &&
                source.document().at("nodes").size()==113, "Large multi-file project did not reopen");
        const auto handoff = session.edit("story.locale.export");
        require(bool(handoff), "Large story did not export");
        const auto root = fs::u8path(handoff.value.at("path").get<std::string>());
        require(fs::file_size(root) <= lua_data::dataBudget,
                "String export produced an oversized root table the Player cannot load");
        const auto descriptor = Json::parse(raw(root.parent_path()/"table.json"));
        require(descriptor == handoff.value.at("table") && descriptor.at("modules").size()==3,
                "Export should separate common text and both chapters");
        auto set = Json::parse(raw(manifest));
        set.at("tables").push_back(descriptor);
        auto decoded = parseLuaLibrarySet(set);
        auto strings = readStory(root);
        lua_data::ModuleBudget budget;
        budget.decode(raw(first));
        budget.decode(raw(second));
        for (const auto& module : decoded.tables.back().modules) {
            const auto path = root.parent_path()/fs::u8path(module).filename();
            const auto part = budget.decode(raw(path));
            const auto& rows = part.at("strings");
            if (rows.contains("line/light53"))
                require(rows.contains("chapter/light") && !rows.contains("line/pan"), "Changed chapter ownership");
            lua_data::mergeModule(strings, part);
        }
        require(strings==story::stringTable(source.document()).at("value") &&
                strings.at("strings").size()==handoff.value.at("count"), "String table round trip lost keys");
        require(!session.edit("story.locale.export",{{"locale","absent"}}), "Accepted an unknown target language");
        const auto locked=raw(second);
        auto edit = Json::parse(locked);
        edit["value"]["nodes"][0]["text"]="Unpublished external edit";
        replaceAtSameTime(second,edit.dump());
        require(!session.edit("story.locale.export") && raw(second)==edit.dump(),
                "An outdated export was published after the chapter changed");
        replaceAtSameTime(second,locked);
        require(session.edit("story.node.patch",{{"node","station49"},{"field","text"},{"value","Revised"}}) &&
                raw(second)==locked && source.document().at("nodes").size()==113,"Large chapter edit failed");
        const auto sample=source.preview("light53",.25);
        require(sample.modules.size()==2 && sample.modules[1].bytes==locked &&
                Json::parse(sample.bytes)["value"]["preview"]["node"]=="light53", "Preview did not freeze the chapter set");
        require(bool(session.edit("history.undo")),"Large chapter edit could not be undone");
    }
    replaceAtSameTime(table,initial);
    replaceAtSameTime(manifest,libraries);
    fs::remove(first);
    fs::remove(second);
}

void scriptWatch(const std::filesystem::path& project) {
    const auto level = project.parent_path() / "assets" / "platform.azurelevel";
    const auto bytes = raw(level);
    auto scene = Json::parse(bytes);
    scene["nodes"][0]["components"]["azure.script"] = {
        {"type","azure.script"}, {"version",1}, {"data",{{"asset","assets:/counter.lua"}}}};
    std::ofstream(level) << scene;
    std::ofstream(level.parent_path() / "counter.lua") << R"(
        local step = 0
        function update()
            step = step + 1
            editor_watch.count = step
            if step == 1 then
                editor_watch.first = false
                editor_watch.precision = 1
            else
                editor_watch.first = nil
                editor_watch.precision = 1.0
                editor_watch.bag = {name="key"}
            end
        end
    )";
    {
        auto context = EditorContext::openProject(project);
        EditorSession session(context, narrative::catalog());
        const auto state = [&] {
            const auto request = session.edit("script.watch");
            require(bool(request), "Watch query failed");
            return request.value;
        };
        require(!state().at("enabled").get<bool>() && !session.edit("script.watch.pin"),
                "Idle editor exposed live fields");
        require(session.execute(EditorCommand::Play) && !session.edit("script.watch.pin"),
                "Empty watch accepted a reference");
        const auto undo = context->canUndo(), redo = context->canRedo();
        session.advance(1.0/60);
        require(session.execute(EditorCommand::Pause) && session.edit("script.watch.pin"),
                "Cannot pin the first fixed step");
        const auto pinned = state();
        require(pinned.at("paused").get<bool>() && pinned.at("pinned").get<bool>() && pinned.at("fields").size() == 3,
                "Pin did not retain three fields");
        session.advance(0.4);
        require(state() == pinned && session.execute(EditorCommand::Step), "Paused watch drifted");
        session.advance(0.4);
        const auto delta = state();
        const auto& fields = delta.at("fields");
        require(fields.size() == 4 && fields[0].at("name") == "count" &&
                fields[0].at("reference") == 1 && fields[0].at("value") == 2 && fields[0].at("change") == "changed",
                "Step did not advance exactly once");
        require(fields[1].at("name") == "first" && fields[1].at("change") == "removed" &&
                fields[1].at("value").is_null() && fields[1].at("reference") == false,
                "Missing boolean confused with false");
        require(fields[2].at("name") == "precision" && fields[2].at("change") == "changed" &&
                fields[2].at("referenceType") == "integer" && fields[2].at("type") == "number",
                "Type-only change hidden");
        require(fields[3].at("group") == "bag" && fields[3].at("name") == "name" &&
                fields[3].at("change") == "added" && fields[3].at("value") == "key",
                "New group missing");
        require(session.edit("script.watch.clear") && !state().at("pinned").get<bool>() &&
                session.edit("script.watch.pin") && context->canUndo() == undo && context->canRedo() == redo,
                "Watch polluted the undo stack");
        require(session.execute(EditorCommand::Stop) && !state().at("pinned").get<bool>() &&
                state().at("fields").empty(), "Stopped instance leaked its fields");
        require(session.execute(EditorCommand::Play) && !state().at("pinned").get<bool>() &&
                session.execute(EditorCommand::Stop), "Reference crossed a play session");
    }
    std::ofstream(level, std::ios::binary) << bytes;
}

void sharedStory(const std::filesystem::path& project) {
    const auto assets = project.parent_path() / "assets";
    const auto table = assets / "story.azluadata";
    const auto before = raw(table);
    auto secondLevel = Json::parse(raw(assets / "platform.azurelevel"));
    secondLevel["id"] = "return-trip";
    std::ofstream(assets / "return-trip.azurelevel") << secondLevel;
    {
        auto first = EditorContext::openProject(project);
        EditorSession session(first, narrative::catalog());
        auto& source = narrative::source(session);
        const auto change = [&](const char* text) {
            return session.edit("story.node.patch", {{"node", "signal"}, {"field", "text"}, {"value", text}});
        };
        const auto activate = [&](const std::string& id) {
            require(bool(session.edit("document.activate", {{"id", id}})), "Switch document");
            session.pollTasks();
            require(session.context().documentId() == id, "Wrong active document");
        };
        require(bool(change("From A")), "First tab write");
        const auto fromA = raw(table);
        auto& a = narrative::sequence(session);
        a.seek({"pan", .5});
        source.setWatching(true);
        source.poll(std::chrono::steady_clock::now());
        require(source.status().at("checking").get<bool>(), "Missing in-flight probe");
        require(bool(session.edit("document.open", {{"path", "assets:/return-trip.azurelevel"}})), "Second tab");
        session.pollTasks();
        const auto second = session.context().documentId();
        auto& b = narrative::sequence(session);
        require(second != first->documentId() && !narrative::source(session).watching() &&
                session.edit("story.describe").value.at("document").at("nodes")[2].at("text") == "From A",
                "Tabs shared a watcher or opened different source bytes");
        b.seek({"quiet", .75});
        require(bool(change("From B")), "Second tab write");
        const auto fromB = raw(table);

        activate(first->documentId());
        require(!session.edit("history.undo") && raw(table) == fromB && first->canUndo(),
                "Inactive history overwrote a different tab");
        require(session.edit("story.source.reload") && !first->canUndo() && source.watching() &&
                a.cursor().id == "pan" && a.cursor().seconds == .5, "Refresh disturbed tab A");
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while (source.status().at("checking").get<bool>() && std::chrono::steady_clock::now() < deadline) {
            source.poll(std::chrono::steady_clock::now());
            std::this_thread::yield();
        }
        require(!source.status().at("checking").get<bool>() && source.document().at("nodes")[2].at("text") == "From B",
                "An older worker displaced the refreshed source");
        activate(second);
        require(b.cursor().id == "quiet" && b.cursor().seconds == .75 &&
                session.edit("history.undo") && raw(table) == fromA, "Refresh in A retired B history");
    }
    replaceAtSameTime(table, before);
}

void reloadChecks(const std::filesystem::path& project) {
    const auto dir = project.parent_path() / "assets";
    const auto table = dir / "story.azluadata", layers = dir / "platform.azure2d";
    const auto original = raw(table), originalScene = raw(layers);
    auto context = EditorContext::openProject(project);
    EditorSession session(context, narrative::catalog());
    auto& source = narrative::source(session);
    auto& sequence = narrative::sequence(session);

    // File history also has to be guarded when no viewport has ever been bound.
    const auto patch = [&](const char* text) {
        return session.edit("story.node.patch", {{"node", "signal"}, {"field", "text"}, {"value", text}});
    };
    require(bool(patch("Line one")), "Patch before opening a view");
    const auto edited = raw(table);
    const auto whitespace = edited + " ";
    replaceAtSameTime(table, whitespace);
    require(!session.edit("history.undo") && raw(table) == whitespace && context->canUndo() && context->undoCount() == 0,
            "Undo overwrote a semantically equal external edit");
    require(!patch("Line two") && raw(table) == whitespace && !narrative::playFrom(session, "pan"),
            "Stale editor data was written or played");
    replaceAtSameTime(table, edited);
    require(session.edit("history.undo") && raw(table) == original, "Guarded undo could not be retried");
    replaceAtSameTime(layers, originalScene + "\n");
    require(!session.edit("history.redo") && context->canRedo() && context->redoCount() == 0 && raw(table) == original,
            "Redo ignored external changes to the related scene");
    replaceAtSameTime(layers, originalScene);
    require(session.edit("history.redo") && raw(table) == edited, "Guarded redo could not be retried");

    const auto scene = source.bindView(layers);
    require(scene && sequence.frame() && sequence.cursor().id == "pan", "Missing initial sample");
    const auto reads = source.status().at("checks");
    for (int i = 0; i < 120; ++i) {
        sequence.seek({"pan", .01 * i});
        source.bindView(layers);
    }
    require(source.status().at("checks") == reads, "Scrubbing reloaded the files");
    require(bool(session.edit("node.create", {{"id", "keep-history"}})), "Scene edit");
    require(bool(session.edit("workbench.sequence.seek", {{"node", "signal"}, {"seconds", .78},
        {"origin", "pan"}, {"originTime", .5}, {"particles", false}, {"mesh", false},
        {"mode", "wipe"}, {"rule", "curtain.png"}})), "Branch seek");
    const auto position = sequence.describe();
    const auto frame = sequence.frame();
    const auto generation = source.generation();
    require(bool(session.edit("story.source.reload")) && source.generation() == generation &&
            sequence.frame() == frame && context->undoCount() == 1, "Unchanged files retired history");
    auto draft = source.document();
    draft["nodes"][2]["text"] = "Draft only";
    sequence.reload(draft);
    require(session.edit("story.describe").value.at("document") != draft,
            "Uncommitted drag was exposed as authored data");
    sequence.reload(source.document());

    const auto lastGood = sequence.frame();
    replaceAtSameTime(table, "{");
    require(!session.edit("story.source.reload") && !source.diagnostic().empty() &&
            sequence.frame() == lastGood && context->undoCount() == 1, "Partial JSON lost the current frame");
    replaceAtSameTime(table, edited);
    auto incompatible = Json::parse(originalScene);
    incompatible["items"][0]["image"] = "town.png";
    replaceAtSameTime(layers, incompatible.dump());
    require(!session.edit("story.source.reload") && sequence.frame() == lastGood &&
            source.generation() == generation && source.bindView(layers) == scene, "Unsafe GPU layout was accepted");
    replaceAtSameTime(layers, originalScene);
    require(session.edit("story.source.reload") && source.diagnostic().empty() &&
            source.generation() == generation && context->undoCount() == 1, "Byte restoration discarded history");
    require(bool(patch("Temporary change")) && session.edit("node.rename", {{"value", "Unrelated"}}) &&
            session.edit("history.undo") && session.edit("history.undo"), "Prepare mixed undo and redo stacks");
    require(context->undoCount() == 1 && context->redoCount() == 1, "Mixed history fixture");
    auto outside = Json::parse(edited);
    outside["value"]["nodes"][2]["text"] = "External";
    auto ambient = Json::parse(originalScene);
    ambient["ambient"][0] = .12;
    replaceAtSameTime(table, outside.dump());
    replaceAtSameTime(layers, ambient.dump());
    const auto loaded = session.edit("story.source.reload");
    require(loaded && loaded.value.at("discardedHistory") == 3 && context->undoCount() == 1 &&
            context->redoCount() == 1 && context->dirty(), "Reload touched unrelated history or dirty state");
    require(sequence.describe() == position && sequence.frame()->camera == frame->camera &&
            !sequence.frame()->particlesEnabled && !sequence.frame()->meshEnabled &&
            sequence.scene()->ambient[0] == .12F && source.document() == outside.at("value"),
            "Re-sampling lost the selected branch, overrides, scene or story");
    require(session.edit("history.redo") && context->selectedNode()->name == "Unrelated" &&
            session.edit("history.undo") && session.edit("history.undo") && !context->canUndo() && raw(table) == outside.dump(),
            "Unrelated history did not remain operable");

    using namespace std::chrono_literals;
    auto now = std::chrono::steady_clock::now();
    const auto pollUntil = [&](auto done) {
        const auto limit = std::chrono::steady_clock::now() + 6s;
        while (!done() && std::chrono::steady_clock::now() < limit) {
            now += 10ms;
            source.poll(now);
            std::this_thread::yield();
        }
        require(done(), "Source watch did not converge");
    };
    require(bool(session.edit("story.source.watch", {{"enabled", true}})), "Watch could not start");
    const auto start = source.generation();
    replaceAtSameTime(table, "{");
    pollUntil([&] { return !source.diagnostic().empty(); });
    require(source.generation() == start && sequence.cursor().seconds == .78, "Watcher displaced valid data");
    replaceAtSameTime(table, original);
    source.poll(now += 1s);
    sequence.seek({"quiet", .43});
    pollUntil([&] { return source.generation() > start; });
    require(sequence.cursor().id == "quiet" && sequence.cursor().seconds == .43 &&
            source.diagnostic().empty() && source.document() == Json::parse(original).at("value"),
            "Watch published a stale cursor or did not recover");
    require(bool(session.edit("story.source.watch", {{"enabled", false}})), "Watch did not stop");
    const auto checks = source.status().at("checks");
    replaceAtSameTime(layers, originalScene);
    source.poll(now + 10s);
    require(source.status().at("checks") == checks && source.generation() == start + 1, "Disabled watch polled");
    require(session.edit("story.source.reload") && source.bindView(layers)->ambient == scene->ambient,
            "Explicit refresh after watch stopped");
}
}

int main(int argc, char** argv) try {
    require(argc == 2, "Expected the visual novel fixture directory");
    const auto fixture = std::filesystem::u8path(argv[1]);
    const auto root = std::filesystem::temp_directory_path() /
        std::filesystem::u8path(std::string(u8"车站剧本-") + newDocumentIdentity());
    std::filesystem::copy(fixture, root, std::filesystem::copy_options::recursive);
    const auto project = root / "project.azureproject";
    const auto storyPath = root / "assets" / "story.azluadata";
    std::filesystem::create_directories(root / "config");
    std::ofstream(root / "config" / "workbench-presets.json") << R"({
  "schemaVersion": 1,
  "drafts": [{"name": "Gold Draft", "values": {
    "layeredLight": 1.0, "bloomStrength": 0.9, "bloomThreshold": 0.5,
    "bloomSoftKnee": 0.4, "lutContribution": 0.8, "lensRain": 0.3,
    "lensRipple": 0.2, "lensRadius": 1.2, "lensWeatherFirst": true
  }}]
})";
    layout_test::contract(project);
    diagnostics_test::graphPages();
    diagnostics_test::storyGraph(project);
    cast_test::contracts(project);
    chapterFiles(project);
    reloadChecks(project);
    sharedStory(project);
    const auto original = readStory(storyPath);
    {
        auto context = EditorContext::openProject(project);
        EditorSession session(context, narrative::catalog());
        const auto description = session.edit("story.describe");
        require(description && description.value.at("bound").get<bool>() && description.value.at("document").at("nodes").size() == 3,
                "Story description did not expose the authored outline");
        const auto strings = session.edit("story.locale.export");
        const auto again = session.edit("story.locale.export");
        require(strings && again && strings.value.at("count")>=8 && strings.value.at("path")!=again.value.at("path"),
                "String export replaced a previous handoff");
        const auto table = readStory(std::filesystem::u8path(strings.value.at("path").get<std::string>()));
        require(table.at("strings").at("line/pan")=="One last train." &&
                table.at("strings").at("choice/pan/1")=="Send signal" && table.at("strings").at("cast/guide")=="Nia" &&
                readStory(storyPath)==original,"String export lost keys or mutated the source");
        auto& sequence = narrative::sequence(session);
        sequence.load(Scene2D::load(root / "assets" / "platform.azure2d").layers(),original);
        sequence.seek({"signal",.78});
        {
            const auto relay = story::timelineClip(*context, "signal-relay");
            const auto score = story::timelineClip(*context, "last-train");
            require(relay.at("length") == .24 && score.at("length") == 4.8, "Incorrect audio lane length");
            for (const auto* clip : {&relay, &score}) {
                const auto& peaks = clip->at("peaks");
                require(peaks.size() == 384 && *std::max_element(peaks.begin(), peaks.end()) > .01 &&
                        *std::min_element(peaks.begin(), peaks.end()) < .01,
                        "Audio lane must reflect the actual source envelope");
            }
            Json clips={{"audio",Json::array({
                {{"entity","signal-relay"},{"volume",1.},{"start",.1},{"duration",.07},{"channel","voice"}},
                {{"entity","signal-relay"},{"volume",.5},{"start",.3},{"duration",.12},{"channel","voice"}},
                {{"entity","signal-relay"},{"volume",1.},{"start",.34},{"duration",.02},{"channel","voice"}}})}};
            require(story::activeCues(clips,.1).size()==1 && story::activeCues(clips,.17).empty() &&
                    story::activeCues(clips,.38).empty(),"Expired clip resurrected after its end or a later cue");
            story::TimelineAudition timed(*context,clips,false);
            require(timed.present(.1)==1 && timed.present(.17)==0 && timed.energy()>.001,
                    "Audition did not start the first clip");
            const auto energy=timed.energy();
            require(timed.present(.28)==0 && timed.energy()==energy,
                    "The audio track leaked into a silent gap");
            require(timed.present(.3)==1 && timed.present(.34)==1 && timed.present(.38)==0,
                    "A repeated finite clip did not retrigger");
            require(timed.present(.01)==0 && timed.present(.24)==0 && timed.present(.13)==1,
                    "A seek into a gap replayed the preceding clip");
            story::TimelineAudition transport(*context, original.at("nodes").at(2), false);
            require(transport.present(.42) == 0 && transport.energy() == 0, "Audio started before the cue");
            require(transport.present(.43) == 1 && transport.present(.50) == 0 && transport.energy() > .001,
                    "Timeline did not mix the source or retriggered the active cue");
            require(transport.present(.2) == 0 && transport.present(.45) == 1, "Audition skipped a backward seek");
            require(transport.present(.3) == 0 && transport.present(.95) == 1,
                    "Audition must seek into the score and skip the finished effect");
            require(transport.present(.15) == 0 && transport.present(6) == 0, "Audition restarted a finished score");
        }
        const auto key = Json{{"node","signal"},{"lane","camera"},{"action","move"},{"index",1},{"time",.9}};
        require(bool(session.edit("story.timeline.key", key)), "Timeline operation rejected");
        const auto moved = sequence.frame()->camera;
        require(moved[0] < 9 && readStory(storyPath)["nodes"][2]["timeline"]["camera"][1]["time"] == .9,
                "Moving the key left a stale preview or file");
        require(bool(session.edit("history.undo")) && sequence.frame()->camera[0] == 9 && readStory(storyPath) == original,
                "Undo changed the file without restoring the sample");
        require(bool(session.edit("history.redo")) && sequence.frame()->camera == moved, "Redo lost edited sample");
        auto stale = key;
        stale["expected"] = original["nodes"][2]["timeline"]["camera"][1];
        stale["time"] = .67;
        require(!session.edit("story.timeline.key", stale) && sequence.frame()->camera == moved &&
                readStory(storyPath)["nodes"][2]["timeline"]["camera"][1]["time"] == .9,
                "A stale gesture overwrote a newer key");
        auto bad = key;
        bad["time"] = 1.;
        require(!session.edit("story.timeline.key", bad) && sequence.frame()->camera == moved,
                "Duplicate key changed live data");
        require(bool(session.edit("history.undo")) && readStory(storyPath) == original, "Invalid edit entered history");
        const auto firstRegion = original.at("hotspots").at(0);
        auto shiftedRegion = firstRegion;
        shiftedRegion["rect"] = {40,70,130,60};
        const Json gesture = {{"action","set"}, {"id","inspect-beacon"}, {"expected",firstRegion}, {"value",shiftedRegion}};
        require(bool(session.edit("story.hotspot.edit", gesture)), "Cannot move hotspot");
        require(!session.edit("story.hotspot.edit", gesture) && readStory(storyPath)["hotspots"][0] == shiftedRegion,
                "Stale drag overwrote another edit");
        require(!session.edit("variable-remove", {{"id","clues"}}), "Removed referenced variable");
        require(bool(session.edit("history.undo")) && readStory(storyPath) == original, "Hotspot undo leaked");
        Json extra = firstRegion;
        extra["id"] = "exit";
        require(!session.edit("story.hotspot.edit", {{"action","add"}, {"id","exit"}, {"value",extra}}) &&
                readStory(storyPath) == original, "A new hotspot closed a loop through quiet");
        require(bool(session.edit("story.node.insert", {{"id","safe-exit"}, {"after","quiet"},
                    {"text","End"}, {"preset","dusk"}, {"duration",1.0}})), "Cannot add hotspot target");
        extra["node"] = "safe-exit";
        require(bool(session.edit("story.hotspot.edit", {{"action","add"}, {"id","exit"}, {"value",extra}})),
                "Hotspot creation failed");
        require(!session.edit("story.hotspot.edit", {{"action","add"}, {"id","exit"}, {"value",extra}}),
                "Duplicate hotspot identifier");
        require(bool(session.edit("story.hotspot.edit", {{"action","remove"}, {"id","exit"}, {"expected",extra}})) &&
                readStory(storyPath)["hotspots"] == original["hotspots"], "Removing wrong hotspot");
        require(bool(session.edit("history.undo")) && bool(session.edit("history.undo")) &&
                bool(session.edit("history.undo")) && readStory(storyPath) == original,
                "Undo after deletion lost previous revision");
        {
            const auto* entry=session.edits().registry().find("story.node.patch");
            require(entry!=nullptr,"Missing dialogue mutation");
            const auto& names=entry->descriptor.parameters.at("properties").at("field").at("enum");
            require(std::count(names.begin(),names.end(),"text")==1 &&
                    std::count(names.begin(),names.end(),"choiceNext")==1 &&
                    std::count(names.begin(),names.end(),"pose")==1,"Incomplete dialogue field schema");
            const auto before=raw(storyPath);
            require(!session.edit("story.node.patch",{{"node","signal"},{"field","command"},{"value","other"}}) &&
                    !session.edit("story.node.patch",{{"node","signal"},{"field","duration"},{"value","fast"}}) &&
                    raw(storyPath)==before,"Invalid line field changed the source");
        }
        const auto changed = session.edit("story.node.patch", {
            {"node", "signal"}, {"field", "text"}, {"value", "Here it is, editor."}});
        require(static_cast<bool>(changed), "Story text patch was rejected");
        require(readStory(storyPath).at("nodes").at(2).at("text") == "Here it is, editor.",
                "Story text patch was not persisted");
        const auto sceneSteps = context->undoCount();
        require(bool(session.edit("document.save")) && context->canUndo() && context->undoCount() == sceneSteps,
                "Level saves must preserve file history without creating a scene edit");
        require(static_cast<bool>(session.edit("history.undo")), "Story patch undo failed");
        require(readStory(storyPath) == original, "Story undo did not restore authored bytes");
        require(bool(session.edit("document.save")) && context->canRedo(), "Level save lost story redo");
        require(static_cast<bool>(session.edit("history.redo")), "Story patch redo failed");
        require(readStory(storyPath).at("nodes").at(2).at("text") == "Here it is, editor.",
                "Story redo did not restore the patch");

        require(static_cast<bool>(session.edit("story.node.insert", {
            {"id", "draft"}, {"after", "pan"}, {"speakerActor", "guide"},
            {"text", "Draft line"}, {"duration", 1.0}, {"preset", "dusk"}})),
                "Story node insertion was rejected");
        require(readStory(storyPath).at("nodes").size() == 4, "Story node insertion was not persisted");
        require(bool(session.edit("document.save")) && bool(session.edit("history.undo")) &&
                readStory(storyPath).at("nodes").size() == 3 && bool(session.edit("history.redo")) &&
                readStory(storyPath).at("nodes").size() == 4, "Node edits must survive level saves");
        require(static_cast<bool>(session.edit("story.node.patch", {
            {"node", "draft"}, {"field", "choiceAdd"}, {"value", {{"text", "Continue"}, {"next", "signal"},
            {"when", {{"lit", false}}}, {"set", {{"lit", true}}}}}})), "Story choice insertion was rejected");
        for (int i=2; i<=6; ++i) {
            require(bool(session.edit("story.node.patch", {{"node","draft"}, {"field","choiceAdd"},
                    {"value",{{"text","Alternative"}, {"next","quiet"}}}})), "Could not add a long choice list");
        }
        const auto rename = [&](unsigned i, const std::string& label) {
            return bool(session.edit("story.node.patch", {{"node","draft"}, {"field","choiceText"},
                    {"choice",i}, {"value",label}}));
        };
        require(rename(5,"Sixth") && rename(0,"First"), "Choice patch rejected inside row budget");
        const auto options = readStory(storyPath).at("nodes").at(1).at("choices");
        require(options.at(5).at("text")=="Sixth" && options.at(0).at("text")=="First" &&
                options.at(1).at("text")=="Alternative", "Changed the wrong choice or patched a copy");
        require(options.at(5).contains("id") && options.at(0).at("id")!=options.at(5).at("id"),
                "New choices need independent translation keys");
        require(bool(session.edit("story.node.patch", {{"node","draft"}, {"field","choiceRemove"},
                {"choice",2}, {"value",Json::object()}})) &&
                readStory(storyPath).at("nodes").at(1).at("choices").at(4)==options.at(5) &&
                bool(session.edit("history.undo")), "Removing a choice reassigned an existing translation key");
        require(static_cast<bool>(session.edit("story.node.pose.patch", {
            {"node", "signal"}, {"actor", "guide"}, {"value", {{"offset", {18, -4}}, {"scale", 1.1}}}})),
                "Story pose patch was rejected");
        const auto posed = readStory(storyPath);
        require(bool(session.edit("document.save")) && bool(session.edit("history.undo")) &&
                readStory(storyPath) != posed && bool(session.edit("history.redo")) &&
                readStory(storyPath) == posed, "Actor edits must survive level saves");
        auto edited = readStory(storyPath);
        require(edited.at("nodes").at(1).at("id") == "draft", "Story insertion order was not persisted");
        require(edited.at("nodes").at(1).at("choices").at(0).at("when").at("lit") == false,
                "Story choice condition was not persisted");
        const auto signal = std::find_if(edited.at("nodes").begin(), edited.at("nodes").end(),
            [](const auto& node) { return node.at("id") == "signal"; });
        require(signal != edited.at("nodes").end() && signal->at("actors").at(0).at("scale") == 1.1,
                "Story pose scale was not persisted");
        require(static_cast<bool>(session.edit("story.node.bind-draft", {
            {"node", "signal"}, {"draft", "Gold Draft"}})), "Workbench Draft binding was rejected");
        edited = readStory(storyPath);
        require(edited.at("nodes").at(3).at("preset") == "Gold Draft" && edited.at("presets").at("Gold Draft").size() >= 4,
                "Workbench Draft was not bound to the Story preset");
        require(static_cast<bool>(session.edit("story.node.patch", {
            {"node", "draft"}, {"field", "audioCue"},
            {"value", {{"entity", "station-hum"}, {"volume", 0.6}, {"fadeSeconds", 0.5}}}})),
                "Story audio cue patch was rejected");
        edited = readStory(storyPath);
        const auto draft = std::find_if(edited.at("nodes").begin(), edited.at("nodes").end(),
            [](const auto& node) { return node.at("id") == "draft"; });
        require(draft != edited.at("nodes").end() && draft->at("audio").at(0).at("fadeSeconds") == 0.5,
                "Story audio fade was not persisted");
        require(static_cast<bool>(session.edit("story.node.reorder", {{"node", "draft"}})),
                "Story node reorder was rejected");
        require(static_cast<bool>(session.edit("story.node.delete", {{"node", "draft"}})),
                "Story node deletion was rejected");
        const auto bytes = [&] { return raw(storyPath); };
        const auto beforePlay = bytes();
        const auto stamp = std::filesystem::last_write_time(storyPath);
        require(!narrative::playFrom(session, "missing") && !session.playing(), "Unknown preview node started playback");
        require(!session.edit("story.preview.play", {{"node", "signal"}, {"seconds", -1}}) && !session.playing(),
                "Invalid preview time started playback");
        require(narrative::playFrom(session, "signal") && session.playing(), "Story current-node play was rejected");
        require(!narrative::playFrom(session, "quiet"), "Another preview replaced a live runtime");
        require(bytes() == beforePlay && std::filesystem::last_write_time(storyPath) == stamp,
                "Starting a preview touched the source dataset");
        require(session.execute(EditorCommand::Stop) && bytes() == beforePlay &&
                std::filesystem::last_write_time(storyPath) == stamp, "Stopping a preview rewrote the source");
        const auto at = session.edit("story.preview.play", {{"node", "quiet"}, {"seconds", 0.25}});
        require(at && at.value.at("seconds") == 0.25 && session.playing(), "Timed preview did not start");
        const auto external = beforePlay + " \n";
        std::ofstream(storyPath, std::ios::binary) << external;
        require(session.execute(EditorCommand::Stop) && !session.playing() && bytes() == external,
                "Stopping a preview clobbered external bytes");
        require(readStory(storyPath).at("nodes").size() == 3, "Story node deletion was not persisted");
    }
    scriptWatch(project);
    {
        auto context = EditorContext::openProject(project);
        EditorSession session(context, narrative::catalog());
        const auto set = root / "assets" / "story.azlualibs";
        auto manifest = Json::parse(std::ifstream(set));
        manifest["tables"][0]["name"] = "dialogue";
        std::ofstream(set) << manifest;
        const auto absent = session.edit("story.describe");
        require(absent && !absent.value.at("bound").get<bool>() && !absent.value.contains("document") &&
                session.lastError().empty(), "An unbound writing panel reported a project error");
        require(!session.edit("story.node.delete", {{"node", "pan"}}),
                "An unbound story accepted a mutation");
        manifest["tables"][0] = {{"name", "story"}, {"asset", "assets:/missing.azluadata"}};
        std::ofstream(set) << manifest;
        require(!session.edit("story.describe"), "A missing declared story was treated as unbound");
    }
    std::filesystem::remove_all(root);
    std::cout << "Story writing patch, validation, undo, redo and reopen passed\n";
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
