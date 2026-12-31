#pragma once

#include "render/reload/RenderReloadService.hpp"

#include <atomic>
#include <optional>
#include <set>
#include <stdexcept>

namespace azurerender::reload {
namespace fs = std::filesystem;

struct Program {
    fs::path source;
    std::string output;
    std::vector<std::string> defines;
    unsigned vulkan = 10;
};

// A missing file is distinct from an empty, valid include. Only the compiler
// worker reads these snapshots. The renderer never rereads edited sources.
using Files = std::map<fs::path, std::optional<std::string>>;
struct Snapshot {
    Files files;
    std::map<std::string, std::set<fs::path>> dependencies;
    bool operator==(const Snapshot& other) const { return files == other.files; }
};
struct Problem : std::runtime_error {
    StructuredDiagnostic entry;
    Problem(const fs::path&, unsigned line, const std::string& code, const std::string& message);
};

struct ShaderInputCache;
class ShaderInputs final {
public:
    explicit ShaderInputs(const RenderReloadSettings&);
    bool needsRead() const;
    Snapshot read() const;
    RenderReloadBatch build(const Snapshot& current, const Snapshot& active, const RenderReloadBatch& base,
                            std::atomic<bool>& cancel, std::uint64_t& compiled) const;
private:
    std::shared_ptr<ShaderInputCache> cache_;
    fs::path source_, binary_;
    std::vector<Program> programs_;
    std::vector<fs::path> materials_;
    bool entireCatalog_ = false;
};

fs::path includePath(const fs::path& root, const fs::path& source, const std::string& name,
                     bool relative, const Files* files = nullptr);
std::vector<char> compile(const Program&, const fs::path& sourceRoot, const Files&);
bool sameInterface(const std::vector<char>& baseline, const std::vector<char>& candidate);
} // namespace azurerender::reload
