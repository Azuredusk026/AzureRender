#pragma once
#include "GraphPreview.hpp"
#include "editor/commands/EditRegistry.hpp"
#include <filesystem>

namespace azurerender::animator_graph {
class GraphDocument final {
public:
    explicit GraphDocument(EditorContext& context) : context_(context) {}
    std::vector<std::string> assetChoices() const;
    std::string selectedFile(const std::filesystem::path& file) const;
    std::string unusedFile(const std::filesystem::path& directory, bool copy) const;
    void open(const Json&);
    void save(const std::string& copy = {});
    void edit(const std::string& action, const Json& args);
    EditRegistry::Restore checkpoint();
    Json describe(bool detail = false) const;
    void playback(const Json& args);
    void tick(EditorSession&, double delta);
    void inputs(EditorSession&, const Json& values);

    const auto& data() const { return data_; }
    const auto& model() const { return model_; }
    const auto& paths() const { return paths_; }
    const auto& preview() const { return preview_; }
    const auto& reference() const { return reference_; }
    const auto& node() const { return node_; }
    auto revision() const { return revision_; }
    const Json& positions(std::size_t layer) const;
    bool dirty() const { return data_ != saved_ && (!saved_ || *data_ != *saved_); }
    std::string error;
    Json view = Json::object();

private:
    void assign(std::shared_ptr<const Json> graph);
    EditorContext& context_;
    std::filesystem::path file_;
    std::string reference_, node_, bytes_, boundState_;
    std::shared_ptr<const Json> data_, saved_;
    Json positions_=Json::object();
    std::shared_ptr<LoadedAsset> model_;
    std::vector<std::string> paths_;
    std::unique_ptr<GraphPreview> preview_;
    std::uint64_t revision_ = 0;
};
}
