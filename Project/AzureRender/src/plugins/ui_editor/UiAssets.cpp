#include "UiDocument.hpp"
#include "assets/Scene2D.hpp"
#include "editor/EditorSession.hpp"
#include "editor/commands/EditTransaction.hpp"
#include "editor/shell/AssetCreation.hpp"

namespace azurerender::ui_editor {
namespace {
namespace fs = std::filesystem;
constexpr auto component = "azure.game-ui";

std::string reference(const EditorContext& c, const std::string& asset) {
    const auto& records = c.assets().records();
    const auto found = records.find(asset);
    if (found != records.end()) return found->second.virtualPath;
    if (asset.find(":/") == std::string::npos) throw EditRejection("Unknown UI Document");
    return asset;
}

std::string attach(EditorContext& c, const std::string& id, const Json& args) {
    if (!c.isProject() || c.scenePath().extension() != ".azurelevel")
        throw EditRejection("Open a project scene to attach a UI Document.");
    const auto* node = c.selectedNode();
    const bool single = node && c.selectedNodes().size() == 1;
    if (args.contains("node") && (!single || node->id != args.at("node")))
        throw EditRejection("Select the target GameObject again.");
    auto fields = single ? c.componentData(node->id, component) : Json{};
    // Never replace a different document, including a layered scene.
    if (!single || (fields.is_object() && !fields.value("asset", "").empty())) {
        if (args.contains("node")) throw EditRejection("This GameObject already has a UI Document.");
        c.createNode({});
        c.setSelectedNodeName("UI Document");
        fields = nullptr;
    }
    if (fields.is_null()) c.addGameplayComponent(component);
    c.setComponentField(component, "asset", id);
    return c.selectedNode()->id;
}

std::string destination(EditorSession& session, const Json& args) {
    auto& c = session.context();
    if (!c.isProject() || c.project().mounts.empty()) throw EditRejection("Open a project first.");
    const auto& mounts = c.project().mounts;
    const auto root = (mounts.count("assets") ? std::string("assets") : mounts.begin()->first) + ":/";
    const auto path = args.contains("destination") ? args.at("destination").get<std::string>() :
        asset_creation::nextPath(c.project(), root, "NewUiDocument", ".rml");
    if (const auto* reason = asset_creation::unavailable(session, path.substr(0, path.rfind('/') + 1)))
        throw EditRejection(reason);
    if (asset_creation::occupied(projectFile(c.project(), path, ".rml")))
        throw EditRejection("Choose an unused UI Document name.");
    return path;
}

// A failed import or component transaction must not leave a new file behind.
// UiFiles already verifies the staged bytes and refuses to overwrite an existing file.
std::string publish(EditorContext& c, const UiFiles& files, const Sources& sources,
                    const std::function<void(const std::string&)>& commit = {}) {
    auto metadata = files.path;
    metadata += ".azmeta";
    if (asset_creation::occupied(files.path)) throw EditRejection("The UI Document name is in use.");
    files.save(c.project(), nullptr, sources);
    try {
        auto id = asset_creation::indexSource(c, files.reference);
        if (commit) commit(id);
        return id;
    } catch (...) {
        if (readSource(files.path) == sources.rml) {
            std::error_code ignored;
            fs::remove(files.path, ignored);
            if (!ignored) fs::remove(metadata, ignored);
        }
        throw;
    }
}
} // namespace

std::string UiDocument::componentDocument(const std::string& asset) const {
    const auto path = reference(context_, asset);
    if (fs::u8path(path).extension() != ".azure2d") return path;
    if (layerVersion_ != context_.assetBindingVersion()) {
        layers_.clear();
        layerVersion_ = context_.assetBindingVersion();
    }
    if (const auto found = layers_.find(path); found != layers_.end()) return found->second;
    const auto layers = Scene2D::load(projectFile(context_.project(), path, ".azure2d")).layers();
    if (!layers || layers->ui.empty()) throw EditRejection("This 2D scene has no RML overlay.");
    const auto file = path.substr(0, path.rfind('/') + 1) + layers->ui;
    const auto resolved = projectFile(context_.project(), file, ".rml");
    for (const auto& [id, record] : context_.assets().records())
        if (record.path == resolved) return layers_[path] = record.virtualPath;
    throw EditRejection("The RML overlay is missing from the project.");
}

const Binding& UiDocument::binding() const {
    if (bindingRevision_ == context_.revision() && bindingVersion_ == context_.assetBindingVersion() &&
        binding_.document == files_.reference) return binding_;
    binding_ = {files_.reference};
    bindingRevision_ = context_.revision();
    bindingVersion_ = context_.assetBindingVersion();
    if (!model() || !context_.isProject()) return binding_;
    for (const auto& [id, record] : context_.assets().records())
        if (record.path == files_.path) { binding_.asset = id; break; }
    for (const auto& node : context_.scene().nodes) {
        const auto data = context_.componentData(node.id, component);
        if (!data.is_object()) continue;
        const auto source = data.value("asset", "");
        if (source.empty()) continue;
        try {
            if (componentDocument(source) != files_.reference) continue;
        } catch (const std::exception&) { continue; } // An unrelated missing asset cannot block the open file.
        if (binding_.node.empty() || &node == context_.selectedNode()) {
            binding_.node = node.id;
            binding_.name = node.name.empty() ? node.id : node.name;
        }
        if (&node == context_.selectedNode()) break;
    }
    return binding_;
}

void UiDocument::save() {
    if (!model()) throw EditRejection("Open a UI Document first.");
    if (saved_) files_.save(context_.project(), &saved_->sources(), model()->sources());
    else publish(context_, files_, model()->sources());
    saved_ = model();
    error.clear();
}

Json UiDocument::createAndAttach(EditorSession& session, const Json& args) {
    if (dirty()) throw EditRejection("Save the current UI Document before creating another one.");
    UiFiles files;
    const auto path = destination(session, args);
    auto next = std::make_shared<const UiDocumentModel>(files.load(context_.project(), path, true));
    session.contentDirectories().cancelRefresh();
    EditTransaction transaction(context_);
    publish(transaction.candidate(), files, next->sources(), [&](const std::string& id) {
        attach(transaction.candidate(), id, args);
        transaction.commit({});
    });
    files_ = std::move(files);
    saved_ = next;
    restore({next, next->root()});
    session.edits().discardSessionHistory("ui-editor");
    session.selection().requestReveal();
    return describe();
}

void registerAssets(EditRegistry& registry, EditorSession& session) {
    using editor_commands::schema;
    const editor_commands::ParameterTypes type;
    registry.add({"ui.create", 1, schema({{"destination", type.text}}, {"destination"}), false, false, true},
        [&session](EditorContext& c, const Json& args) {
            UiFiles files;
            const auto path = destination(session, args);
            const auto source = files.load(c.project(), path, true);
            session.contentDirectories().cancelRefresh();
            return Json{{"asset", publish(c, files, source)}};
        });
    registry.add({"ui.create-and-attach", 1, schema({{"destination", type.text}, {"node", type.text}}), true, false, true},
        [&session](EditorContext&, const Json& args) { return document(session).createAndAttach(session, args); });
    registry.add({"ui.attach", 1, schema({{"asset", type.text}, {"node", type.text}}, {"asset"}), true, true, true},
        [](EditorContext& c, const Json& args) {
            const auto path = reference(c, args.at("asset"));
            const auto id = c.assets().idForPath(path);
            UiFiles files;
            files.load(c.project(), path, false);
            return Json{{"node", attach(c, id, args)}, {"asset", id}};
        });
    registry.add({"ui.open", 1, schema({{"document", type.text}, {"node", type.text}, {"asset", type.text},
                  {"create", type.boolean}, {"discard", type.boolean}}), false, false, true},
        [&session](EditorContext& c, const Json& args) {
            if (args.count("document") + args.count("node") + args.count("asset") != 1 ||
                (args.value("create", false) && !args.contains("document")))
                throw EditRejection("Open one UI Document by path, asset or GameObject.");
            auto& doc = document(session);
            std::string path;
            if (args.contains("node")) {
                const auto data = c.componentData(args.at("node"), component);
                if (!data.is_object()) throw EditRejection("The GameObject has no UI Document.");
                const auto asset = data.value("asset", "");
                if (!asset.empty()) path = doc.componentDocument(asset);
            } else if (args.contains("asset")) path = reference(c, args.at("asset"));
            else path = args.at("document");
            if (path.empty() && !args.contains("node")) throw EditRejection("Choose a UI Document.");
            const bool refocus = !args.contains("document") && doc.files().reference == path && !args.value("discard", false);
            if (!refocus) {
                doc.open(path, args.value("create", false), args.value("discard", false));
                session.edits().discardSessionHistory("ui-editor");
            }
            if (args.contains("node")) session.selection().set({args.at("node").get<std::string>()});
            return doc.describe();
        });
}
} // namespace azurerender::ui_editor
