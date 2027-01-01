#include "plugins/narrative/authoring/StorySourceSession.hpp"

#include "assets/Layered2DBindings.hpp"
#include "plugins/narrative/AuthoringBindings.hpp"
#include "assets/Scene2D.hpp"
#include "editor/EditorContext.hpp"
#include "editor/commands/EditService.hpp"
#include "plugins/narrative/authoring/StorySourceFiles.hpp"
#include "plugins/narrative/authoring/StoryCast.hpp"
#include "plugins/narrative/preview/StorySequencePreview.hpp"
#include "plugins/narrative/stages/StoryAsset.hpp"
#include "runtime/StoryDirector.hpp"
#include "runtime/IScriptRuntime.hpp"
#include "narrative/NarrativeCommandRegistry.hpp"
#include "narrative/CommandValidation.hpp"
#include <algorithm>
#include <cmath>
#include <optional>
#include <set>
#include <future>
#include <stdexcept>
#include <utility>

namespace azurerender::story {
namespace {
using Json = nlohmann::json;
using Clock = std::chrono::steady_clock;
using Snapshot = std::shared_ptr<const source::Files>;
using Scene = std::shared_ptr<const Layered2DScene>;
using namespace std::chrono_literals;

void readDocument(StorySequencePreview& preview,const source::Files& files,Scene scene,
                  const narrative::EditorStageBindings::Readers& readers, Json* positions = nullptr) {
    auto graph=source::assemble(files,nullptr,positions);
    auto catalog=source::commandCatalog(files);
    if (!files.binding.asset.empty()) {
        preview.loadProgram({},std::move(graph),std::move(catalog),{programProjection});
    } else if (files.stage) {
        auto projection=readers.projection(source::parse(*files.stage),graph,scene);
        preview.loadProgram(std::move(scene),std::move(graph),std::move(catalog),std::move(projection));
    } else preview.load(std::move(scene),std::move(graph),std::move(catalog));
}

struct Candidate {
    Snapshot files;
    Json positions = Json::object();
    Scene layers;
    StorySequencePreview preview;
    bool pending = false, rebind = false;
    std::string error;
};

// Each probe owns its inputs. No editor objects, Vulkan handles or file writes
// are reachable from a worker. Wait for two equal observations of new bytes.
Candidate probe(const source::Binding& binding, const Snapshot& previous, const Scene& layers,
                const narrative::EditorStageBindings::Readers& readers,
                bool debounce = false, const Snapshot& observed = {},
                const Snapshot& invalid = {}, const std::string& lastError = {}) {
    Candidate result;
    try {
        const auto files = std::make_shared<source::Files>(source::read(binding, previous.get()));
        if (previous && *files == *previous) {
            result.files = previous;
            return result;
        }
        if (debounce && previous && previous->manifest!=files->manifest) {
            result.rebind = true;
            return result;
        }
        result.files = files;
        if (invalid && *invalid == *files) {
            result.error = lastError;
            return result;
        }
        if (debounce && (!observed || !(*files == *observed))) {
            result.pending = true;
            return result;
        }
        if (files->layers) {
            const bool samePath = previous && previous->binding.layers == binding.layers;
            if (samePath && previous->layers == files->layers) result.layers = layers;
            else {
                result.layers = Scene2D::parse(Json::parse(*files->layers)).layers();
                if (samePath && layers && (!result.layers || !sameLayeredBindings(*layers, *result.layers)))
                    throw std::invalid_argument("2D resource bindings changed. Reopen the project to rebuild them.");
            }
        }
        if (files->table) readDocument(result.preview,*files,result.layers,readers,&result.positions);
    } catch (const std::exception& error) {
        result.error = error.what();
    }
    return result;
}

void sampleStart(StorySequencePreview& preview) {
    const auto* value = preview.value();
    if (value && value->value("storyVersion", 1) == 2 && preview.cursor().id.empty())
        preview.seek({value->at("start").get<std::string>(), 0.});
}

// A standalone story is runnable after every complete edit. A dialogue with
// no continuation ends automatically. Connecting a port extends it again.
void updateEndings(Json& document) {
    for (auto& node : document.at("nodes")) {
        if (node.contains("command")) continue;
        if (node.contains("next") || (node.contains("choices") && !node.at("choices").empty()))
            node.erase("ending");
        else node["ending"]=true;
    }
}

Json retainedPositions(const Json& positions, const Json& document) {
    auto retained = Json::object();
    if (!positions.empty()) for (const auto& row : document.at("nodes")) {
        const auto& id=row.at("id").get_ref<const std::string&>();
        if (positions.contains(id)) retained[id]=positions.at(id);
    }
    return retained;
}
} // namespace

struct StorySourceSession::Impl {
    std::shared_ptr<const narrative::AuthoringBindings> catalogBindings;
    const narrative::EditorStageBindings::Readers readers;
    EditorContext& context;
    EditService& edits;
    StorySequencePreview& preview;
    Snapshot accepted, observed, rejectedFiles;
    // Only standalone assets defer writes. The disk snapshot protects Save
    // against external edits, including after a history step across a save.
    Snapshot disk;
    std::shared_ptr<const StoryDocument> saved;
    Json savedPositions = Json::object();
    mutable std::uint64_t comparedGeneration = 0;
    mutable bool modified = false;
    std::string pinnedAsset, director;
    std::optional<std::uint64_t> sceneRevision;
    std::uint64_t indexVersion = 0;
    std::filesystem::path viewPath;
    Scene viewLayers;
    std::uint64_t viewVersion = 0;
    // A timeline gesture can temporarily sample a draft in preview. Keep the
    // authoritative graph separate until a command commits it.
    std::shared_ptr<const StoryDocument> authored;
    std::shared_ptr<const Json> draft;
    std::shared_ptr<const Json> beforeDraft;
    Json positions = Json::object();
    Scene layers;
    bool watch = false, viewBound = false;
    std::uint64_t generation = 0, checks = 0, reloads = 0, rejected = 0, retired = 0, reused = 0;
    std::uint64_t assetRevision = 0, epoch = 0, runningEpoch = 0;
    std::string diagnostic;
    Clock::time_point due{};
    std::future<Candidate> worker;

    Impl(EditorContext& context, EditService& edits, StorySequencePreview& preview,
         std::shared_ptr<const narrative::AuthoringBindings> bindings)
        : catalogBindings(bindings ? std::move(bindings)
                       : std::make_shared<const narrative::AuthoringBindings>(
                             narrative::AuthoringBindings{narrative::standardStageViews(),{}})),
          readers(catalogBindings->stages.readers()), context(context), edits(edits), preview(preview) {}

    void setError(std::string message) {
        if (!message.empty() && message != diagnostic) ++rejected;
        diagnostic = std::move(message);
        preview.setDiagnostic(diagnostic);
    }

    void invalidateProbe() {
        ++epoch;
        observed.reset();
        rejectedFiles.reset();
        due = {};
    }

    void publish(Snapshot files, StorySequencePreview next, Scene scene) {
        invalidateProbe();
        if (!accepted && files && (files->commands || files->gameplay || files->stage)) watch = true;
        accepted = std::move(files);
        draft.reset();
        beforeDraft.reset();
        layers = std::move(scene);
        authored = next.graph();
        preview = std::move(next);
        diagnostic.clear();
        assetRevision = context.assetRevision();
        ++generation;
    }

    void mount(const source::Files& files,StorySequencePreview& target) {
        if (files.stage) {
            target.bind(catalogBindings->stages.create(context,source::parse(*files.stage),target.scene()));
            if (files.gameplay)
                catalogBindings->checkGameplay(context,files,*target.graph()->projection().program());
        }
    }

    const Snapshot& baseline() const { return disk ? disk : accepted; }

    bool dirty() const {
        if (draft) return true;
        if (!saved) return false;
        // The window title, binding bar and Save guards poll every frame.
        // Compare large immutable graphs once per edit, including undo.
        if (comparedGeneration != generation) {
            modified = positions != savedPositions ||
                       (saved != authored && saved->value() != authored->value());
            comparedGeneration = generation;
        }
        return modified;
    }

    void accept(Candidate result, bool notify, bool discard = false) {
        if (!result.error.empty()) {
            rejectedFiles = std::move(result.files);
            throw std::invalid_argument(result.error);
        }
        if (!discard && result.files == baseline()) {
            setError({});
            observed.reset();
            rejectedFiles.reset();
            assetRevision = context.assetRevision();
            return;
        }
        if (!discard && dirty()) throw std::invalid_argument("Save or discard the current story before switching assets.");
        if (result.files) mount(*result.files,result.preview);
        const auto& cursor = preview.cursor();
        const bool standalone = result.files && !result.files->binding.asset.empty();
        if (!standalone || (accepted && accepted->binding.asset == result.files->binding.asset))
            result.preview.resample(cursor);
        // Preserve an intentional reset. Select the entry for a newly bound
        // graph or when the previously selected node disappeared.
        if (standalone || !cursor.id.empty() || (viewBound && !preview.value())) sampleStart(result.preview);
        if (accepted) {
            retired += edits.discardSessionHistory(historyScope);
            ++reloads;
        }
        if (notify) context.notifyAuthoredAssetChanged();
        positions = std::move(result.positions);
        savedPositions = positions;
        saved = standalone ? result.preview.graph() : nullptr;
        disk = standalone ? result.files : nullptr;
        publish(std::move(result.files), std::move(result.preview), std::move(result.layers));
    }

    void refresh(bool notify) {
        invalidateProbe();
        ++checks;
        try {
            const auto binding = source::resolve(context, disk ? disk->binding.asset : "");
            accept(probe(binding, baseline(), layers, readers), notify);
        } catch (const std::exception& error) {
            setError(error.what());
            throw;
        }
    }

    void synchronize();

    void ensure() {
        synchronize();
        if (!accepted || !accepted->table) refresh(false);
    }

    void replace(Snapshot files, StorySequencePreview next) {
        auto destination = next.scene();
        if (!next.graph() || static_cast<bool>(layers) != static_cast<bool>(destination))
            throw std::invalid_argument("Story source changed while editing");
        if (files->gameplay)
            catalogBindings->checkGameplay(context,*files,*next.graph()->projection().program());
        if (disk) source::verify(context, *disk);
        else if (*files == *accepted) source::verify(context, *accepted);
        else {
            source::replace(context, *accepted, *files, destination && destination->items.size() < layers->items.size());
            context.notifyAuthoredAssetChanged();
        }
        publish(std::move(files), std::move(next), std::move(destination));
    }

    void commit(Json document) {
        if (!accepted || !accepted->table) throw std::invalid_argument("No story table is bound");
        auto files=std::make_shared<source::Files>(source::distribute(*accepted,std::move(document)));
        auto next=preview;
        next.reload(source::assemble(*files));
        auto retained=retainedPositions(positions,next.graph()->value());
        replace(std::move(files),std::move(next));
        positions=std::move(retained);
    }
};

StorySourceSession::StorySourceSession(EditorContext& context, EditService& edits, StorySequencePreview& preview,
                                       std::shared_ptr<const narrative::AuthoringBindings> catalogBindings)
    : impl_(std::make_unique<Impl>(context, edits, preview, std::move(catalogBindings))) {}
StorySourceSession::~StorySourceSession() = default;

void StorySourceSession::Impl::synchronize() {
    if (!context.isProject() || (sceneRevision == context.revision() &&
                                 indexVersion == context.assetBindingVersion())) return;
    sceneRevision = context.revision();
    indexVersion = context.assetBindingVersion();
    const auto current = disk ? disk->binding.asset : std::string{};
    // Retain the current draft even if the scene is changed or undone.
    const bool unsaved = dirty();
    const auto& locked = unsaved ? current : pinnedAsset;
    std::vector<std::pair<std::string,std::string>> choices;
    std::string failure;
    for (const auto& node : context.scene().nodes) {
        const auto data = context.componentData(node.id,game::StoryDirector::type);
        if (!data.is_object() || data.value("storyAsset","").empty()) continue;
        try {
            const auto& asset = storyRecord(context.assets(),data.at("storyAsset")).id;
            if ((!locked.empty() && asset != locked) || (unsaved && current.empty())) continue;
            if (node.id == director) choices.insert(choices.begin(),{node.id,asset});
            else choices.emplace_back(node.id,asset);
        } catch (const std::exception& e) { failure = e.what(); }
    }
    const auto bind = [&](const std::string& id) {
        if (id != director) {
            director = id;
            ++generation;
        }
    };
    for (const auto& [id, asset] : choices) {
        try {
            if (asset != current || (disk && context.assets().resolve(asset) != disk->binding.table)) {
                ++checks;
                accept(probe(source::resolve(context,asset),baseline(),layers,readers),false);
            }
            bind(id);
            return;
        } catch (const std::exception& e) { failure = e.what(); }
    }
    bind({});
    if (!locked.empty()) {
        try {
            if (disk && !unsaved && context.assets().resolve(locked) != disk->binding.table) refresh(false);
        } catch (const std::exception& e) { setError(e.what()); }
        return;
    }
    if (disk) accept(probe(source::resolve(context),baseline(),layers,readers),false);
    if (!failure.empty()) setError(failure);
}

void StorySourceSession::synchronize() { impl_->synchronize(); }
const std::string& StorySourceSession::director() const noexcept { return impl_->director; }
const std::string& StorySourceSession::asset() const noexcept {
    static const std::string empty;
    return impl_->disk ? impl_->disk->binding.asset : empty;
}
bool StorySourceSession::dirty() const { return impl_->dirty(); }

void StorySourceSession::openAsset(const std::string& reference, const std::string& node) {
    auto& s = *impl_;
    if (!s.context.isProject() || reference.empty()) throw std::invalid_argument("Select a Story Asset.");
    const auto binding = source::resolve(s.context,reference);
    if (binding.asset != asset() || !dirty()) {
        ++s.checks;
        s.accept(probe(binding,s.baseline(),s.layers,s.readers),true);
    }
    s.pinnedAsset = node.empty() ? binding.asset : std::string{};
    s.director = node;
    s.sceneRevision.reset();
    s.synchronize();
}

void StorySourceSession::followScene() {
    if (dirty()) throw std::invalid_argument("Save or discard the current story before switching assets.");
    impl_->pinnedAsset.clear();
    impl_->sceneRevision.reset();
    impl_->synchronize();
}

void StorySourceSession::save() {
    auto& s = *impl_;
    if (pendingRoutes()) throw std::invalid_argument("Connect the remaining outputs before saving.");
    if (!s.accepted || !s.accepted->table) throw std::invalid_argument("Select a Story Asset.");
    source::verify(s.context,*s.baseline());
    if (!s.disk || !dirty()) return;
    auto graph = s.authored->value();
    if (!s.positions.empty()) graph["editorPositions"] = s.positions;
    auto files = std::make_shared<source::Files>(source::distribute(*s.disk,std::move(graph)));
    compileAsset(unpackAsset(source::parse(*files->table)));
    source::replace(s.context,*s.disk,*files,false);
    try {
        auto index = s.context.assets();
        index.refresh();
        if (index.idForPath(files->binding.reference) != files->binding.asset)
            throw std::invalid_argument("The Story Asset identity changed.");
        s.context.assets() = std::move(index);
    } catch (...) {
        source::replace(s.context,*files,*s.disk,false);
        throw;
    }
    s.disk = std::move(files);
    s.saved = s.authored;
    s.savedPositions = s.positions;
    // The director may have been reassigned while editing was locked to
    // this file. Re-evaluate the scene only after publishing the edit.
    s.sceneRevision.reset();
    s.context.notifyAuthoredAssetChanged();
    s.invalidateProbe();
    s.setError({});
    ++s.generation;
}

void StorySourceSession::revert() {
    auto& s = *impl_;
    if (!s.disk) throw std::invalid_argument("Select a standalone Story Asset.");
    s.accept(probe(source::resolve(s.context,asset()),{},s.layers,s.readers),true,true);
    s.sceneRevision.reset();
}

Scene StorySourceSession::bindView(const std::filesystem::path& scene) {
    auto& s = *impl_;
    try {
        s.synchronize();
        if (s.disk) {
            // A stand-alone dialogue must not replace an unrelated UI Document.
            if (scene.extension() != ".azure2d") return {};
            if (s.viewPath != scene || s.viewVersion != s.context.assetBindingVersion()) {
                s.viewLayers = Scene2D::load(scene).layers();
                s.viewPath = scene;
                s.viewVersion = s.context.assetBindingVersion();
            }
            return s.viewLayers;
        }
    } catch (const std::exception& error) { s.setError(error.what()); return s.layers; }
    if (s.accepted && s.accepted->binding.view != scene) {
        s.retired += s.edits.discardSessionHistory(historyScope);
        s.publish({}, {}, {});
        s.positions.clear();
        s.viewBound = false;
    }
    try {
        const auto generation = s.generation;
        if (!s.accepted) s.refresh(false);
        else if (s.assetRevision != s.context.assetRevision()) {
            // An atomic file replacement also refreshes the Project index.
            // Rebinding the same table here would bypass the watcher's two
            // stable reads and replace the GPU bindings in the index frame.
            // With Auto Reload off, only an explicit reload reads new bytes.
            if (!s.accepted->table || !s.accepted->binding.sameRoot(source::resolve(s.context)))
                s.refresh(false);
            else s.assetRevision = s.context.assetRevision();
        }
        if (generation == s.generation && s.accepted && s.accepted->stage) {
            auto updated = s.preview;
            s.mount(*s.accepted,updated);
            updated.resample(s.preview.cursor());
            s.preview = std::move(updated);
        }
        if (!s.viewBound) sampleStart(s.preview);
        s.viewBound = true;
    } catch (const std::exception& error) { s.setError(error.what()); }
    return s.layers;
}

Json StorySourceSession::describe() {
    auto& s = *impl_;
    s.ensure();
    if (!s.accepted->table) return {{"bound", false}};
    auto modules=Json::array();
    for (const auto& module : s.accepted->binding.modules) modules.push_back(module.reference);
    return {{"bound",true},{"path",s.accepted->binding.table.u8string()},
            {"reference",s.accepted->binding.reference},{"asset",asset()},{"director",s.director},{"dirty",dirty()},
            {"modules",std::move(modules)},{"document",editing()},
            {"pendingRoutes",pendingRoutes()},{"positions",s.positions},{"generation",s.generation},
            {"commands",s.authored->catalog()->descriptors()}};
}

const Json& StorySourceSession::document() {
    impl_->ensure();
    if (!impl_->authored) throw std::invalid_argument("The project has no Story data table");
    return impl_->authored->value();
}

const narrative::NarrativeCommandRegistry& StorySourceSession::commands() {
    document();
    return *impl_->authored->catalog();
}

const Json& StorySourceSession::editing() {
    return impl_->draft ? *impl_->draft : document();
}

bool StorySourceSession::pendingRoutes() const noexcept { return bool(impl_->draft); }

void StorySourceSession::discardRoutes() {
    if (!pendingRoutes()) throw std::invalid_argument("There is no draft to discard.");
    impl_->positions=*impl_->beforeDraft;
    impl_->beforeDraft.reset();
    impl_->draft.reset();
    impl_->sceneRevision.reset();
    impl_->invalidateProbe();
    ++impl_->generation;
}

void StorySourceSession::arrange(const Json& positions) {
    auto& s=*impl_;
    std::set<std::string> nodes;
    for (const auto& row : editing().at("nodes")) nodes.insert(row.at("id"));
    auto candidate=s.positions;
    for (const auto& point : positions) {
        const auto id=point.at("node").get<std::string>();
        const double x=point.at("x"), y=point.at("y");
        if (!nodes.erase(id) || !(std::abs(x)<=1.e7 && std::abs(y)<=1.e7))
            throw std::invalid_argument("Invalid or duplicate node position.");
        candidate[id]={x,y};
    }
    if (candidate==s.positions) throw std::invalid_argument("The node position has not changed.");
    s.positions=std::move(candidate);
    ++s.generation;
}

void StorySourceSession::writeGraph(Json candidate) {
    auto& s=*impl_;
    if (s.disk) updateEndings(candidate);
    // Exercise the real document validator on a private copy. Temporary
    // destinations never enter the editable graph, player, preview or files.
    auto check=candidate;
    const auto& rows=check.at("nodes");
    const auto line=std::find_if(rows.begin(),rows.end(),[](const auto& node){ return !node.contains("command"); });
    const auto& fallback=line!=rows.end() ? *line : rows.front();
    const auto input=narrative::defaultInput(fallback,commands());
    bool pending=false;
    for (auto& node : check.at("nodes")) {
        if (node.contains("choices")) for (auto& edge : node.at("choices")) {
            if (edge.contains("next") || edge.contains("link")) continue;
            if (edge.contains("input")) throw std::invalid_argument("Connect this choice to a node.");
            edge["next"]=fallback.at("id");
            pending=true;
        }
        if (node.contains("command")) for (auto& edge : node.at("command").at("routes")) {
            if (!edge.is_object() || !edge.empty()) continue;
            edge={{"next",fallback.at("id")},{"input",input}};
            pending=true;
        }
    }
    if (check.contains("hotspots")) for (auto& area : check.at("hotspots")) {
        if (area.contains("node")) continue;
        area["node"]=fallback.at("id");
        pending=true;
    }
    if (pending) {
        source::verify(s.context,*s.baseline());
        auto preview=s.preview;
        preview.reload(std::move(check));
        if (!s.draft) s.beforeDraft=std::make_shared<const Json>(s.positions);
        s.positions=retainedPositions(s.positions,candidate);
        s.draft=std::make_shared<const Json>(std::move(candidate));
        s.invalidateProbe();
        ++s.generation;
        return;
    }
    s.commit(std::move(candidate));
}

void StorySourceSession::write(Json document) {
    if (pendingRoutes()) throw std::invalid_argument("Connect the remaining outputs or discard the draft first.");
    if (impl_->disk) updateEndings(document);
    impl_->commit(std::move(document));
}

Json StorySourceSession::instantiateCast(const Json& request) {
    if (pendingRoutes()) throw std::invalid_argument("Connect the remaining outputs or discard the draft first.");
    // Validate the complete scene and merged book before staging either file.
    // External hot reload retains the original sameLayeredBindings guard.
    auto candidate = document();
    auto& s = *impl_;
    if (!s.accepted->layers || !s.preview.layeredTools())
        throw std::invalid_argument("No layered document is bound");
    auto scene = Json::parse(*s.accepted->layers);
    auto args = request;
    args["mapping"] = appendCastSprites(candidate, scene, request);
    auto bytes = std::make_shared<const std::string>(scene.dump(2) + "\n");
    if (bytes->size() > source::sceneByteLimit) throw std::invalid_argument("Layered scene is too large.");
    auto layers = Scene2D::parse(scene).layers();
    if (!layers) throw std::invalid_argument("Expected a layered scene.");
    const auto id = request.at("id").get<std::string>();
    auto actor = copyCast(candidate, *layers, args);
    candidate.at("cast")[id] = std::move(actor);
    const auto revision = candidate.value("revision",0u)+1u;
    candidate["revision"] = revision;
    auto files = std::make_shared<source::Files>(source::distribute(*s.accepted, std::move(candidate)));
    files->layers = std::move(bytes);
    StorySequencePreview next;
    readDocument(next,*files,std::move(layers),s.readers);
    s.mount(*files,next);
    next.resample(s.preview.cursor());
    s.replace(std::move(files), std::move(next));
    return {{"id",id},{"mapping",args.at("mapping")},{"revision",revision}};
}

void StorySourceSession::splitChapters() {
    if (pendingRoutes()) throw std::invalid_argument("Connect the remaining outputs or discard the draft first.");
    const auto& value=document();
    auto& s=*impl_;
    auto files=std::make_shared<source::Files>(source::split(s.context,*s.accepted,value));
    auto next = s.preview;
    next.reload(source::assemble(*files));
    s.replace(std::move(files), std::move(next));
}

std::function<void()> StorySourceSession::checkpoint() {
    document();
    // Session edits may own both files. Open/reload still retires the entire
    // history scope. replace() checks all on-disk bytes, even on undo/redo.
    return [this, target = impl_->accepted, cursor = impl_->preview.cursor(),
            scene = impl_->layers, reload = impl_->reloads, draft=impl_->draft,
            beforeDraft=impl_->beforeDraft, positions=impl_->positions] {
        auto& s = *impl_;
        if (!s.accepted || !s.accepted->binding.sameRoot(target->binding) || s.reloads != reload)
            throw std::invalid_argument("Story asset binding changed");
        if (s.accepted != target) {
            StorySequencePreview restored;
            readDocument(restored,*target,scene,s.readers);
            s.mount(*target,restored);
            restored.seek(cursor);
            s.replace(target, std::move(restored));
        } else if (s.draft!=draft || s.positions!=positions) {
            source::verify(s.context,*s.baseline());
            s.invalidateProbe();
            ++s.generation;
        } else return;
        s.draft=draft;
        s.beforeDraft=beforeDraft;
        s.positions=positions;
    };
}

ScriptDatasetSnapshot StorySourceSession::preview(const std::string& node, double seconds) {
    document();
    if (!impl_->authored->contains(node) || !(seconds>=0 && seconds<=86400))
        throw std::invalid_argument("Invalid story preview");
    source::verify(impl_->context, *impl_->accepted);
    return source::snapshot(*impl_->accepted,{{"node",node},{"seconds",seconds}});
}

Json StorySourceSession::status() const {
    const auto& s = *impl_;
    return {{"bound", s.accepted && s.accepted->table}, {"watching", s.watch},{"pendingRoutes",pendingRoutes()},
            {"asset",asset()},{"director",s.director},{"dirty",dirty()},
            {"modules",s.accepted ? s.accepted->modules.size() : 0}, {"checking", s.worker.valid()}, {"generation", s.generation}, {"checks", s.checks},
            {"reloads", s.reloads}, {"rejected", s.rejected}, {"discardedHistory", s.retired},
            {"bindingReuses", s.reused}, {"diagnostic", s.diagnostic}};
}

const std::string& StorySourceSession::diagnostic() const noexcept { return impl_->diagnostic; }
std::uint64_t StorySourceSession::generation() const noexcept { return impl_->generation; }
void StorySourceSession::reload() {
    impl_->sceneRevision.reset();
    impl_->synchronize();
    impl_->refresh(true);
}
bool StorySourceSession::watching() const noexcept { return impl_->watch; }
void StorySourceSession::noteBindingReuse() noexcept { ++impl_->reused; }

void StorySourceSession::setWatching(bool enabled) {
    if (enabled) document();
    impl_->watch = enabled;
    impl_->invalidateProbe();
}

void StorySourceSession::poll(Clock::time_point now) {
    auto& s = *impl_;
    if (!s.watch || !s.accepted || !s.accepted->table) return;
    try {
        if (s.worker.valid()) {
            if (s.worker.wait_for(0ms) != std::future_status::ready) return;
            auto result = s.worker.get();
            if (s.runningEpoch != s.epoch) return;
            if (result.rebind) { s.refresh(true); s.due=now+500ms; return; }
            if (result.pending) {
                s.observed = std::move(result.files);
                s.due = now + 130ms;
                return;
            }
            s.due = now + 500ms;
            if (result.files && result.files != s.baseline() && result.error.empty())
                source::verify(s.context, *result.files);
            s.accept(std::move(result), true);
        }
        if (now < s.due) return;
        s.due = now + 500ms;
        ++s.checks;
        s.runningEpoch = s.epoch;
        s.worker = std::async(std::launch::async, [files = s.baseline(), scene = s.layers, readers = s.readers,
                              observed = s.observed, invalid = s.rejectedFiles, error = s.diagnostic] {
            return probe(files->binding, files, scene, readers, true, observed, invalid, error);
        });
    } catch (const std::exception& error) { s.setError(error.what()); s.due=now+500ms; }
}
} // namespace azurerender::story
