#pragma once
#include "GraphCompiler.hpp"
#include "editor/commands/EditRegistry.hpp"
#include <chrono>
#include <future>
#include <memory>

namespace azurerender { class EditorSession; }

namespace azurerender::material_graph {
namespace fs = std::filesystem;
struct Source {
    std::string asset, reference;
    std::string sourceAsset, sourcePath;
    fs::path material, graph, shader;
    std::string materialBytes, graphBytes, shaderBytes;
    static std::vector<std::string> choices(const EditorContext&);
    static std::string create(EditorSession&,const std::string& destination);
    static std::string unusedFile(const EditorContext&,const fs::path& directory,bool graphSource=false);
    static Source locate(EditorSession&,const std::string& reference,bool create);
    const std::string& displayPath() const { return sourcePath.empty() ? reference : sourcePath; }
    const std::string& displayAsset() const { return sourceAsset.empty() ? asset : sourceAsset; }
    Graph read() const;
    void publish(EditorSession&,const Graph&,const Program&,const Bake&);
};
Paths imagePaths(const EditorContext&,const Program&);
void report(EditorSession&,const std::exception&,const std::string& asset={});

// Only generated, validated instructions are installed in the private shader
// workspace. Removing the provider retires its contribution there as well.
class ShaderWorkspace {
public:
    ~ShaderWorkspace();
    bool active() const { return !file_.empty(); }
    const std::string& diagnostic() const { return diagnostic_; }
    void restore(EditorSession&);
    void update(EditorSession&,const std::string& asset,const Program&);
private:
    using Hooks = std::map<std::string,std::string>;
    void install(Hooks);
    bool started_ = false;
    fs::path file_;
    std::string last_, diagnostic_;
    Hooks hooks_;
};

class GraphDocument {
public:
    explicit GraphDocument(ShaderWorkspace& workspace) : workspace_(workspace) {}
    void open(EditorSession&,const Json& args);
    void change(const EditorContext&,const std::string& action,const Json&);
    void save(EditorSession&);
    void deferPublishForFrame() { editingField_=true; }
    void tick(EditorSession&);
    EditRegistry::Restore checkpoint();
    Json describe(bool includeGraph=false) const;
    const Graph* graph() const { return current_.get(); }
    const Source& source() const { return source_; }
    bool pending() const { return current_!=published_; }
    std::uint64_t revision() const { return revision_; }
    std::uint64_t openVersion() const { return openVersion_; }
    const Json& positions() const { return positions_; }
    void validate(const EditorContext&, const Graph&) const;
    std::string error;
private:
    using Snapshot = std::shared_ptr<const Graph>;
    using Clock = std::chrono::steady_clock;
    void assign(Snapshot);
    void publish(EditorSession&,const Program&,const Bake&);
    ShaderWorkspace& workspace_;
    Source source_;
    Snapshot current_, published_, working_;
    Json positions_ = Json::object(); // Per open graph, outside the shader source.
    std::uint64_t revision_=0;
    std::uint64_t openVersion_=0;
    std::uint64_t workingVersion_=0;
    Clock::time_point due_{};
    Program program_;
    std::future<Bake> job_;
    bool editingField_=false;
    bool failed_=false;
    std::string publishedKey_;
};
}
