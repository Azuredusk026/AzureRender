#pragma once

#include "UiFiles.hpp"
#include "editor/plugins/IDirtyDocument.hpp"
#include "editor/commands/EditRegistry.hpp"
#include <memory>

namespace azurerender::ui_editor {

using Json = nlohmann::json;
using Model = std::shared_ptr<const UiDocumentModel>;
struct Binding {
    std::string document, asset, node, name;
};

class UiDocument final : public IDirtyDocument, public std::enable_shared_from_this<UiDocument> {
public:
    UiDocument(EditorContext&, const std::string& initial);
    const UiFiles& files() const { return files_; }
    const Model& model() const { return state_.model; }
    Key selection() const { return state_.selected; }
    std::uint64_t generation() const { return generation_; }
    bool dirty() const override;
    void open(const std::string& name, bool create, bool discard);
    Json createAndAttach(EditorSession&, const Json&);
    const Binding& binding() const;
    std::string componentDocument(const std::string& asset) const;
    void save() override;
    void select(Key key);
    void apply(const std::string& operation, const Json&);
    EditRegistry::Restore checkpoint();
    Json describe(bool tree = false) const;
    std::string error;
private:
    struct Snapshot { Model model; Key selected = none; };
    EditorContext& context_;
    UiFiles files_;
    Snapshot state_;
    Model saved_;
    std::uint64_t generation_ = 0;
    mutable Binding binding_;
    mutable std::uint64_t bindingRevision_ = 0, bindingVersion_ = 0, layerVersion_ = 0;
    mutable std::map<std::string, std::string> layers_;
    void restore(Snapshot state);
};

UiDocument& document(EditorSession&);
void registerEdits(EditRegistry&, EditorSession&);
void registerAssets(EditRegistry&, EditorSession&);
} // namespace azurerender::ui_editor
