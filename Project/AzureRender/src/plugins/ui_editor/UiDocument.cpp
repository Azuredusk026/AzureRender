#include "UiDocument.hpp"
#include "StyleSheet.hpp"
#include "editor/EditorSession.hpp"
#include <algorithm>

namespace azurerender::ui_editor {

UiDocument& document(EditorSession& session) { return session.documentService<UiDocument>(); }

UiDocument::UiDocument(EditorContext& context, const std::string& initial) : context_(context) {
    if (!initial.empty()) {
        try { open(initial, false, false); }
        catch (const std::exception& ex) { error = ex.what(); }
    }
}

bool UiDocument::dirty() const {
    return model() && (!saved_ || (saved_ != model() && !(saved_->sources() == model()->sources())));
}

void UiDocument::open(const std::string& name, bool create, bool discard) {
    if (dirty() && !discard) throw EditRejection("Save the current UI or explicitly discard its changes");
    if (name.empty() && !create) {
        files_ = {};
        saved_.reset();
        restore({});
        return;
    }
    if (!context_.isProject()) throw EditRejection("Open a project first.");
    UiFiles candidate;
    auto next = std::make_shared<const UiDocumentModel>(candidate.load(context_.project(), name, create));
    files_ = std::move(candidate);
    saved_ = create ? nullptr : next;
    restore({next, next->root()});
}
void UiDocument::select(Key key) {
    if (!model() || !model()->editable(key)) throw EditRejection("Select a visible tree entry");
    state_.selected = key;
}

void UiDocument::restore(Snapshot state) {
    if (state_.model != state.model) ++generation_;
    state_ = std::move(state);
    error.clear();
}

EditRegistry::Restore UiDocument::checkpoint() {
    if (!model()) throw EditRejection("No open UI document");
    return [owner = weak_from_this(), snapshot = state_] {
        auto doc = owner.lock();
        if (!doc) throw EditRejection("UI document closed");
        doc->restore(snapshot);
    };
}

void UiDocument::apply(const std::string& operation, const Json& args) {
    if (!model()) throw EditRejection("No open UI document");
    if (args.contains("generation") && args.at("generation") != generation_)
        throw EditRejection("UI document changed during editing");
    const auto& current = *model();
    const auto key = args.value("key", selection());
    if (!current.editable(key)) throw EditRejection("Unknown UI node");
    Key selected = key;
    std::size_t inserted = none;
    Sources next;
    if (args.contains("styles")) rcss::validateChanges(args.at("styles").get<Fields>());
    if (operation == "ui.insert" || operation == "ui.move") {
        const auto parent = args.value("parent", selection());
        const auto before = args.value("before", none);
        inserted = current.destination(parent, before) + (current.at(parent).closed ? 1 : 0);
        if (operation == "ui.insert") next = current.insert(parent, before, args.at("kind").get<std::string>());
        else {
            next = current.move(key, parent, before);
            const auto& old = current.at(key);
            if (inserted >= old.finish.end) inserted -= old.finish.end - old.start.begin;
        }
    } else if (operation == "ui.duplicate") {
        inserted = current.at(key).finish.end;
        next = current.duplicate(key);
    } else if (operation == "ui.remove") {
        next = current.erase(key);
        selected = current.at(key).parent;
    } else if (operation == "ui.patch") {
        Change change{args.value("attributes", Fields{}), args.value("styles", Fields{})};
        if (args.contains("text")) change.text = args.at("text").get<std::string>();
        next = current.patch(key, change);
    } else if (operation == "ui.rule") {
        next = current.rule(args.at("href"), args.at("selector"), args.at("styles").get<Fields>());
    } else throw EditRejection("Unknown UI operation");
    if (next == current.sources()) throw EditRejection("No UI change");
    auto candidate = std::make_shared<const UiDocumentModel>(std::move(next));
    if (inserted != none) {
        const auto& list = candidate->elements();
        const auto it = std::lower_bound(list.begin(), list.end(), inserted,
            [](const auto& element, std::size_t offset) { return element.start.begin < offset; });
        if (it == list.end() || it->start.begin != inserted) throw EditRejection("Invalid insertion point");
        selected = static_cast<Key>(it - list.begin());
    }
    restore({std::move(candidate), selected});
}

Json UiDocument::describe(bool tree) const {
    Json result{{"document", files_.reference}, {"dirty", dirty()}, {"generation", generation_},
                {"loaded", bool(model())}, {"error", error}};
    result["asset"] = binding().asset;
    result["node"] = binding().node;
    if (!model()) return result;
    result["key"] = selection();
    const auto& e = model()->at(selection());
    result["id"] = e.get("id");
    result["tag"] = e.tag;
    if (!tree) return result;
    result["root"] = model()->root();
    result["styles"] = model()->inlineStyle(selection());
    result["nodes"] = Json::array();
    result["sheets"] = Json::array();
    for (const auto& file : files_.sheets) result["sheets"].push_back(file.first);
    for (Key k = model()->root(); k < model()->elements().size(); ++k) {
        if (!model()->editable(k)) continue;
        const auto& item = model()->at(k);
        Json node{{"key", k}, {"tag", item.tag}, {"children", item.children}, {"attributes", Json::object()}};
        if (k != model()->root()) node["parent"] = item.parent;
        for (const auto& [name, attr] : item.attributes) node["attributes"][name] = attr.text;
        result["nodes"].push_back(std::move(node));
    }
    return result;
}
} // namespace azurerender::ui_editor
